//   ____  __   __        ______        __
//  / __ \/ /__/ /__ ___ /_  __/__ ____/ /
// / /_/ / / _  / -_|_-<_ / / / -_) __/ _ \
// \____/_/\_,_/\__/___(@)_/  \__/\__/_// /
//  ~~~ oldes.huhuman at gmail.com ~~~ /_/
//
// Project: Rebol/Bzip2 extension
// SPDX-License-Identifier: MIT
// =============================================================================
// Command implementations of the Rebol/Bzip2 extension.
//
// One function per command; the enum, the declarations, the dispatch table
// and the `_init` handler are all generated from bzip2.reb. COMMAND,
// OPT_SERIES, FRM_IS_HANDLE, RETURN_ERROR, RETURN_HANDLE and APPEND_STRING
// come from reb-ext-common.h, pulled in by gen-bzip2.h.
//

#include "gen-bzip2.h"
#include <stdio.h> // snprintf, used by the APPEND_STRING macro

// Tests that argument `n` is one of our handles, which was not released yet.
#define ARG_Is_Codec(n) \
	((FRM_IS_HANDLE(n, Handle_Bzip2Encoder) || FRM_IS_HANDLE(n, Handle_Bzip2Decoder)) \
	 && IS_USED_HOB(RXA_HANDLE_CONTEXT(frm, n)) \
	 && RXA_HANDLE_CONTEXT(frm, n)->handle != NULL)

static const REBYTE* ERR_NO_COMPRESS   = (const REBYTE*)"Bzip2 compression failed.";
static const REBYTE* ERR_NO_DECOMPRESS = (const REBYTE*)"Bzip2 decompression failed.";
static const REBYTE* ERR_BAD_SIZE      = (const REBYTE*)"Invalid output size limit (/size).";
static const REBYTE* ERR_BAD_MAX       = (const REBYTE*)"Invalid /max (must be >= 0).";
static const REBYTE* ERR_INVALID_HANDLE = (const REBYTE*)"Invalid bzip2 streaming handle.";
static const REBYTE* ERR_NO_ENCODER    = (const REBYTE*)"Failed to create bzip2 encoder.";
static const REBYTE* ERR_NO_DECODER    = (const REBYTE*)"Failed to create bzip2 decoder.";
static const REBYTE* ERR_STREAM_CLOSED = (const REBYTE*)"Bzip2 stream is already finished.";

typedef struct Bzip2StreamCtx {
	bz_stream strm;
	int is_encoder;
	int inited;
	int lib_closed;
} Bzip2StreamCtx;

static void bzip2_ctx_library_close(Bzip2StreamCtx *c) {
	if (!c || !c->inited || c->lib_closed)
		return;
	if (c->is_encoder)
		BZ2_bzCompressEnd(&c->strm);
	else
		BZ2_bzDecompressEnd(&c->strm);
	c->lib_closed = 1;
}

int Bzip2Handle_mold(REBHOB *hob, REBSER *str) {
	size_t len;
	if (!str || !hob) return 0;
	SERIES_TAIL(str) = 0;
	APPEND_STRING(str, "bzip2:%s:%p",
		(hob->sym == Handle_Bzip2Encoder) ? "enc" : "dec",
		(void *)hob->handle);
	return (int)len;
}

int Bzip2Handle_free(void *hndl) {
	REBHOB *hob = (REBHOB *)hndl;
	Bzip2StreamCtx *ctx;

	if (!hob)
		return 0;
	ctx = (Bzip2StreamCtx *)hob->handle;
	if (ctx) {
		bzip2_ctx_library_close(ctx);
		RL_MEM_FREE(RL, ctx);
		hob->handle = NULL;
	}
	UNMARK_HOB(hob);
	return 0;
}

/* Upper limit of one-shot decompressed output. */
#define BZIP2_DECOMP_MAX_OUT ((REBU64)MAX_I32)

COMMAND cmd_bzip2_version(RXIFRM *frm, void *ctx) {
	const char *ver = BZ2_bzlibVersion();
	REBCNT n = (REBCNT)strlen(ver);
	REBSER *s = RL_MAKE_STRING(n + 1, FALSE);
	memcpy(STR_HEAD(s), ver, n + 1);
	SERIES_TAIL(s) = n;
	RXA_SERIES(frm, 1) = s;
	RXA_TYPE(frm, 1) = RXT_STRING;
	RXA_INDEX(frm, 1) = 0;
	return RXR_VALUE;
}

int CompressBzip2(const REBYTE *input, REBLEN len, REBCNT level, REBSER **output, REBINT *error) {
	unsigned int bound = (unsigned int)(len + (len / 100) + 600);
	if (bound > MAX_I32) return FALSE;

	*output = RL_MAKE_BINARY((REBLEN)bound);

	unsigned int destLen = (unsigned int)SERIES_AVAIL(*output);
	// The native COMPRESS passes NO_LIMIT when it got no /level.
	int blockSize = (level == NO_LIMIT) ? 6
		: (level == 0) ? 9 : MAX(1, MIN(9, (int)level));

	int ret = BZ2_bzBuffToBuffCompress(
		(char *)BIN_HEAD(*output), &destLen,
		(char *)input, (unsigned int)len,
		blockSize,
		0,
		0
	);

	if (ret != BZ_OK) {
		if (error) *error = ret;
		return FALSE;
	}

	SERIES_TAIL(*output) = (REBLEN)destLen;
	return TRUE;
}

COMMAND cmd_bzip2_compress(RXIFRM *frm, void *ctx) {
	REBSER *data    = RXA_SERIES(frm, 1);
	REBINT index    = RXA_INDEX(frm, 1);
	REBFLG ref_part = RXA_REF(frm, 2);
	REBLEN length   = SERIES_TAIL(data) - index;
	REBINT level    = RXA_REF(frm, 4) ? RXA_INT32(frm, 5) : 6;
	REBSER *output  = NULL;
	REBINT  error   = 0;

	if (ref_part) length = (REBLEN)MAX(0, MIN(length, RXA_INT64(frm, 3)));

	if (!CompressBzip2((const REBYTE*)BIN_SKIP(data, index), length, (REBCNT)level, &output, &error)) {
		RETURN_ERROR(ERR_NO_COMPRESS);
	}

	RXA_SERIES(frm, 1) = output;
	RXA_TYPE(frm, 1) = RXT_BINARY;
	RXA_INDEX(frm, 1) = 0;
	return RXR_VALUE;
}

/* Makes a decoder handle. The state is kept in a handle, so it is released
   by the GC even when a Rebol error interrupts the decoding. */
static REBHOB *bzip2_make_decoder_hob(void) {
	REBHOB *hob = RL_MAKE_HANDLE_CONTEXT(Handle_Bzip2Decoder);
	Bzip2StreamCtx *c;

	if (!hob)
		return NULL;
	c = (Bzip2StreamCtx *)RL_MEM_ALLOC(RL, sizeof(Bzip2StreamCtx));
	if (!c)
		return NULL;
	memset(c, 0, sizeof(*c));
	if (BZ2_bzDecompressInit(&c->strm, 0, 0) != BZ_OK) {
		RL_MEM_FREE(RL, c);
		return NULL;
	}
	c->inited = 1;
	hob->handle = c;
	return hob;
}

/* Prepares the decoder for the next of concatenated streams (a valid .bz2
   file may hold more of them), keeping the input not used yet. */
static int bzip2_restart_decoder(Bzip2StreamCtx *c) {
	char *next_in = c->strm.next_in;
	unsigned int avail_in = c->strm.avail_in;

	BZ2_bzDecompressEnd(&c->strm);
	memset(&c->strm, 0, sizeof(c->strm));
	if (BZ2_bzDecompressInit(&c->strm, 0, 0) != BZ_OK) {
		c->lib_closed = 1;
		return FALSE;
	}
	c->strm.next_in = next_in;
	c->strm.avail_in = avail_in;
	return TRUE;
}

/* Core one-shot decompress. The output is cut at `limit` (NO_LIMIT for none),
   and it is an error when it would be longer than `max_alloc` (0 for none). */
static int decompress_bzip2_impl(
	const REBYTE *input,
	REBLEN len,
	REBCNT limit,
	REBU64 max_alloc,
	REBSER **output,
	REBINT *error
) {
	REBU64 cap = BZIP2_DECOMP_MAX_OUT;
	REBU64 want, size;
	REBSER *ser;
	REBHOB *hob;
	Bzip2StreamCtx *c;
	bz_stream *s;
	int ret = BZ_OK;
	int result = FALSE;

	if (max_alloc != 0 && max_alloc < cap)
		cap = max_alloc;
	/* the most output which is going to be made */
	want = (limit != NO_LIMIT && (REBU64)limit < cap) ? (REBU64)limit : cap;
	size = (limit != NO_LIMIT) ? want : MIN((REBU64)len << 2, want);

	*output = ser = RL_MAKE_BINARY((REBLEN)size);
	if (len == 0 || want == 0)
		return TRUE;

	hob = bzip2_make_decoder_hob();
	if (!hob) {
		if (error) *error = BZ_MEM_ERROR;
		return FALSE;
	}
	c = (Bzip2StreamCtx *)hob->handle;
	s = &c->strm;
	s->next_in = (char *)input;
	s->avail_in = (unsigned int)len;

	for (;;) {
		REBLEN tail = SERIES_TAIL(ser);
		if (tail >= want) {
			/* With /size the output is just cut, else it is too long. */
			result = (limit != NO_LIMIT && want == (REBU64)limit);
			ret = BZ_OUTBUFF_FULL;
			break;
		}
		if (SERIES_AVAIL(ser) == 0) {
			RL_EXPAND_SERIES(ser, tail, (REBCNT)MIN((REBU64)SERIES_REST(ser), want - tail));
			SERIES_TAIL(ser) = tail;
		}
		s->next_out = (char *)BIN_SKIP(ser, tail);
		s->avail_out = (unsigned int)MIN((REBU64)SERIES_AVAIL(ser), want - tail);
		ret = BZ2_bzDecompress(s);
		SERIES_TAIL(ser) = (REBLEN)((REBYTE *)s->next_out - BIN_HEAD(ser));
		if (ret == BZ_STREAM_END) {
			if (s->avail_in == 0) {
				result = TRUE;
				break;
			}
			if (!bzip2_restart_decoder(c))
				break;
			continue;
		}
		if (ret != BZ_OK)
			break;
		if (s->avail_in == 0 && s->avail_out > 0) {
			ret = BZ_UNEXPECTED_EOF; /* truncated input */
			break;
		}
	}
	Bzip2Handle_free(hob);
	if (!result && error) *error = ret;
	return result;
}

/* Registered with Rebol as codec decoder (DECOMPRESS_FUNC). */
int DecompressBzip2(const REBYTE *input, REBLEN in_len, REBLEN out_limit, REBSER **output, REBINT *error) {
	return decompress_bzip2_impl(input, in_len, (REBCNT)out_limit, 0, output, error);
}

COMMAND cmd_bzip2_decompress(RXIFRM *frm, void *ctx) {
	REBSER *data    = RXA_SERIES(frm, 1);
	REBINT index    = RXA_INDEX(frm, 1);
	REBFLG ref_part = RXA_REF(frm, 2);
	REBI64 length   = SERIES_TAIL(data) - index;
	REBCNT limit_u  = NO_LIMIT;
	REBU64 max_alloc = 0;
	REBSER *output  = NULL;
	REBINT  error   = 0;

	if (ref_part) length = MAX(0, MIN(length, RXA_INT64(frm, 3)));
	if (length < 0 || length > MAX_I32) {
		RETURN_ERROR(ERR_NO_DECOMPRESS);
	}

	if (RXA_REF(frm, 4)) {
		REBI64 lim = RXA_INT64(frm, 5);
		if (lim < 0) {
			RETURN_ERROR(ERR_BAD_SIZE);
		}
		if (lim > (REBI64)MAX_I32) {
			limit_u = (REBCNT)MAX_I32;
		} else {
			limit_u = (REBCNT)lim;
		}
	}

	if (RXA_REF(frm, 6)) {
		REBI64 ma = RXA_INT64(frm, 7);
		if (ma < 0) {
			RETURN_ERROR(ERR_BAD_MAX);
		}
		max_alloc = (ma > (REBI64)MAX_I32) ? (REBU64)MAX_I32 : (REBU64)ma;
	}

	if (!decompress_bzip2_impl((const REBYTE*)BIN_SKIP(data, index), (REBLEN)length, limit_u, max_alloc, &output, &error)) {
		RETURN_ERROR(ERR_NO_DECOMPRESS);
	}

	RXA_SERIES(frm, 1) = output;
	RXA_TYPE(frm, 1) = RXT_BINARY;
	RXA_INDEX(frm, 1) = 0;
	return RXR_VALUE;
}

/* --- Streaming (bz_stream) ------------------------------------------------ */

/* Expands the buffer to have at least min_free bytes past its tail. The
   space for the terminator is not counted: a buffer filled up to its last
   byte would be read past its end when expanded (or terminated). */
static int bzip2_ensure_avail_out(REBSER *buf, REBLEN min_free) {
	REBLEN tail = SERIES_TAIL(buf);
	while (SERIES_AVAIL(buf) < min_free) {
		RL_EXPAND_SERIES(buf, tail, SERIES_REST(buf));
		SERIES_TAIL(buf) = tail;
	}
	return TRUE;
}

/* Flushes the encoder into the buffer. libbzip2 returns BZ_FLUSH_OK while
   there is more to write and BZ_RUN_OK once the flush is complete. */
static int bzip2_flush(bz_stream *s, REBSER *buffer) {
	int ret;
	do {
		REBLEN tail;
		bzip2_ensure_avail_out(buffer, 4096);
		tail = SERIES_TAIL(buffer);
		s->next_out = (char *)BIN_SKIP(buffer, tail);
		s->avail_out = (unsigned int)SERIES_AVAIL(buffer);
		ret = BZ2_bzCompress(s, BZ_FLUSH);
		SERIES_TAIL(buffer) = (REBLEN)((REBYTE *)s->next_out - BIN_HEAD(buffer));
	} while (ret == BZ_FLUSH_OK);
	return ret == BZ_RUN_OK;
}

COMMAND cmd_bzip2_make_encoder(RXIFRM *frm, void *ctx) {
	int block = RXA_REF(frm, 1)
		? MAX(1, MIN(9, RXA_INT32(frm, 2)))
		: 6;
	Bzip2StreamCtx *c = (Bzip2StreamCtx *)RL_MEM_ALLOC(RL, sizeof(Bzip2StreamCtx));
	REBHOB *hob;
	int ret;

	if (!c)
		RETURN_ERROR(ERR_NO_ENCODER);
	memset(c, 0, sizeof(*c));
	c->is_encoder = 1;
	ret = BZ2_bzCompressInit(&c->strm, block, 0, 0);
	if (ret != BZ_OK) {
		RL_MEM_FREE(RL, c);
		RETURN_ERROR(ERR_NO_ENCODER);
	}
	c->inited = 1;
	hob = RL_MAKE_HANDLE_CONTEXT(Handle_Bzip2Encoder);
	if (!hob) {
		BZ2_bzCompressEnd(&c->strm);
		RL_MEM_FREE(RL, c);
		RETURN_ERROR(ERR_NO_ENCODER);
	}
	hob->handle = c;
	RETURN_HANDLE(hob);
}

COMMAND cmd_bzip2_make_decoder(RXIFRM *frm, void *ctx) {
	REBHOB *hob = bzip2_make_decoder_hob();
	if (!hob)
		RETURN_ERROR(ERR_NO_DECODER);
	RETURN_HANDLE(hob);
}

COMMAND cmd_bzip2_write(RXIFRM *frm, void *ctx) {
	REBHOB *hob = RXA_HANDLE_CONTEXT(frm, 1);
	REBSER *data = OPT_SERIES(2);
	REBINT index = RXA_INDEX(frm, 2);
	REBOOL ref_flush = RXA_REF(frm, 3);
	REBOOL ref_finish = RXA_REF(frm, 4);
	Bzip2StreamCtx *ctxx;
	REBSER *buffer;
	bz_stream *s;
	int ret;

	if (!ARG_Is_Codec(1)) RETURN_ERROR(ERR_INVALID_HANDLE);
	ctxx = (Bzip2StreamCtx *)hob->handle;
	if (ctxx->lib_closed) {
		RETURN_ERROR(ERR_STREAM_CLOSED);
	}
	s = &ctxx->strm;
	buffer = hob->series;

	if (!data) {
		if (!buffer)
			return RXR_NONE;
		/* NONE is only meaningful for encoders (finish); decoders ignore. */
		if (hob->sym != Handle_Bzip2Encoder)
			return RXR_NONE;
		ref_finish = TRUE;
	} else {
		s->next_in = (char *)BIN_SKIP(data, index);
		s->avail_in = (unsigned int)(SERIES_TAIL(data) - index);
		if (buffer == NULL) {
			REBLEN init = (REBLEN)MAX(65536, (REBINT)s->avail_in * 2 + 256);
			buffer = hob->series = RL_MAKE_BINARY(init);
			if (!buffer)
				RETURN_ERROR(ERR_NO_COMPRESS);
			SERIES_TAIL(buffer) = 0;
		}
		if (!bzip2_ensure_avail_out(buffer, (REBLEN)MAX(4096, (REBINT)s->avail_in + 256)))
			RETURN_ERROR(ERR_NO_COMPRESS);
	}

	if (hob->sym == Handle_Bzip2Encoder) {
		while (data && s->avail_in > 0) {
			REBLEN tail = SERIES_TAIL(buffer);
			if (!bzip2_ensure_avail_out(buffer, 4096))
				RETURN_ERROR(ERR_NO_COMPRESS);
			tail = SERIES_TAIL(buffer);
			s->next_out = (char *)BIN_SKIP(buffer, tail);
			s->avail_out = (unsigned int)SERIES_AVAIL(buffer);
			ret = BZ2_bzCompress(s, BZ_RUN);
			SERIES_TAIL(buffer) = (REBLEN)((REBYTE *)s->next_out - BIN_HEAD(buffer));
			if (ret != BZ_OK && ret != BZ_RUN_OK)
				RETURN_ERROR(ERR_NO_COMPRESS);
		}
		if (ref_flush && !ref_finish && !bzip2_flush(s, buffer))
			RETURN_ERROR(ERR_NO_COMPRESS);
		if (ref_finish) {
			for (;;) {
				REBLEN tail = SERIES_TAIL(buffer);
				if (!bzip2_ensure_avail_out(buffer, 4096))
					RETURN_ERROR(ERR_NO_COMPRESS);
				tail = SERIES_TAIL(buffer);
				s->next_out = (char *)BIN_SKIP(buffer, tail);
				s->avail_out = (unsigned int)SERIES_AVAIL(buffer);
				ret = BZ2_bzCompress(s, BZ_FINISH);
				SERIES_TAIL(buffer) = (REBLEN)((REBYTE *)s->next_out - BIN_HEAD(buffer));
				if (ret == BZ_STREAM_END) {
					bzip2_ctx_library_close(ctxx);
					break;
				}
				if (ret != BZ_FINISH_OK && ret != BZ_OK && ret != BZ_RUN_OK)
					RETURN_ERROR(ERR_NO_COMPRESS);
			}
		}
	} else if (data && s->avail_in > 0) {
		for (;;) {
			REBLEN tail = SERIES_TAIL(buffer);
			if (!bzip2_ensure_avail_out(buffer, 4096))
				RETURN_ERROR(ERR_NO_DECOMPRESS);
			tail = SERIES_TAIL(buffer);
			s->next_out = (char *)BIN_SKIP(buffer, tail);
			s->avail_out = (unsigned int)SERIES_AVAIL(buffer);
			ret = BZ2_bzDecompress(s);
			SERIES_TAIL(buffer) = (REBLEN)((REBYTE *)s->next_out - BIN_HEAD(buffer));
			if (ret == BZ_STREAM_END) {
				/* More input is the next of concatenated streams. */
				if (!bzip2_restart_decoder(ctxx))
					RETURN_ERROR(ERR_NO_DECOMPRESS);
				if (s->avail_in == 0)
					break;
				continue;
			}
			if (ret != BZ_OK)
				RETURN_ERROR(ERR_NO_DECOMPRESS);
			if (s->avail_in == 0)
				break;
			if (s->avail_out == 0)
				continue;
		}
	}

	if (ref_flush || ref_finish) {
		REBLEN tail = SERIES_TAIL(buffer);
		REBSER *output = RL_MAKE_BINARY(tail);
		const REBYTE *err = (hob->sym == Handle_Bzip2Encoder)
			? ERR_NO_COMPRESS
			: ERR_NO_DECOMPRESS;
		if (!output)
			RETURN_ERROR(err);
		COPY_MEM(BIN_HEAD(output), BIN_HEAD(buffer), tail);
		SERIES_TAIL(output) = tail;
		SERIES_TAIL(buffer) = 0;
		RXA_SERIES(frm, 1) = output;
		RXA_TYPE(frm, 1) = RXT_BINARY;
		RXA_INDEX(frm, 1) = 0;
	}
	return RXR_VALUE;
}

COMMAND cmd_bzip2_read(RXIFRM *frm, void *ctx) {
	REBHOB *hob = RXA_HANDLE_CONTEXT(frm, 1);
	Bzip2StreamCtx *ctxx;
	REBSER *buffer;
	bz_stream *s;

	if (!ARG_Is_Codec(1)) RETURN_ERROR(ERR_INVALID_HANDLE);
	ctxx = (Bzip2StreamCtx *)hob->handle;
	if (!(buffer = hob->series))
		return RXR_NONE;
	s = &ctxx->strm;

	if (hob->sym == Handle_Bzip2Encoder && !ctxx->lib_closed && !bzip2_flush(s, buffer))
		RETURN_ERROR(ERR_NO_COMPRESS);

	{
		REBLEN tail = SERIES_TAIL(buffer);
		REBSER *output = RL_MAKE_BINARY(tail);
		const REBYTE *err = (hob->sym == Handle_Bzip2Encoder)
			? ERR_NO_COMPRESS
			: ERR_NO_DECOMPRESS;
		if (!output)
			RETURN_ERROR(err);
		COPY_MEM(BIN_HEAD(output), BIN_HEAD(buffer), tail);
		SERIES_TAIL(output) = tail;
		SERIES_TAIL(buffer) = 0;
		RXA_SERIES(frm, 1) = output;
		RXA_TYPE(frm, 1) = RXT_BINARY;
		RXA_INDEX(frm, 1) = 0;
	}
	return RXR_VALUE;
}
