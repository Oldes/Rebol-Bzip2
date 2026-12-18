REBOL [
	Title:   "Rebol Bzip2 Extension"
	Name:    bzip2
	Version: 1.1.0
	Needs:   3.22.5
	Author:  @Oldes
	License: MIT
	Options: [delay]
	Url:     https://github.com/Oldes/Rebol-Bzip2
	Exports: []
	Purpose: {
		Bzip2 (de)compression - one-shot and streaming - plus registration
		of "bzip2" as a compression method usable from Rebol's
		compress/decompress natives.

		Data only - never evaluated. The C header (gen-bzip2.h) and the
		command table (gen-bzip2.c) are generated from this file by
		make-extension.r3.
	}
]

;; ---------------------------------------------------------------------------
;; Banner put on top of the generated files.
logo: {//   ____  __   __        ______        __
//  / __ \/ /__/ /__ ___ /_  __/__ ____/ /
// / /_/ / / _  / -_|_-<_ / / / -_) __/ _ \
// \____/_/\_,_/\__/___(@)_/  \__/\__/_// /
//  ~~~ oldes.huhuman at gmail.com ~~~ /_/
//
// Project: Rebol/Bzip2 extension
// SPDX-License-Identifier: MIT
// =============================================================================
// NOTE: auto-generated file, do not modify!}

;; ---------------------------------------------------------------------------
;; C-side configuration
;;
;; NOTE: `bzlib.h` is carried here rather than by `c-include:`, which the
;; generator emits only for the library build.
c-header: {
#include "bzlib.h"

extern REBCNT Handle_Bzip2Encoder;
extern REBCNT Handle_Bzip2Decoder;

int Bzip2Handle_mold(REBHOB *hob, REBSER *str);
int Bzip2Handle_free(void *hndl);

int CompressBzip2(const REBYTE *input, REBLEN len, REBCNT level, REBSER **output, REBINT *error);
int DecompressBzip2(const REBYTE *input, REBLEN in_len, REBLEN out_limit, REBSER **output, REBINT *error);
}

;; ---------------------------------------------------------------------------
;; No `handles:` block: the `bzip2-encoder` and `bzip2-decoder` types are
;; registered in Bzip2_Init (bzip2-ext.c) and have no path-accessible field,
;; so there is nothing to collect or document here.

;; ---------------------------------------------------------------------------
;; Commands. Order is significant - it fixes the command indices.
;; The `_init` command is injected as the first one by the generator.
commands: [
	version: ["Libbzip2 version string (BZ2_bzlibVersion)"]
	compress: [
		"Compress data using bzip2"
		data [binary! any-string!] "Input data to compress."
		/part                      "Limit the input data to a given length."
		 length [integer!]         "Length of input data."
		/level quality [integer!]  "Block size 100k: 1 (fast) to 9 (best)."
	]
	decompress: [
		"Decompress bzip2 data"
		data [binary! any-string!] "Input data to decompress."
		/part                      "Limit the input data to a given length."
		 length [integer!]         "Length of input data."
		/size                      "Limit the output size."
		 bytes [integer!]          "Maximum number of uncompressed bytes."
		/max                       "Cap allocated output (ZIP bomb guard)."
		 ceiling [integer!]        "Maximum bytes to allocate while decompressing."
	]

	;; Streaming API (bz_stream)
	make-encoder: [
		"Create a new bzip2 encoder handle."
		/level quality [integer!] "Block size 100k: 1 (fast) to 9 (best)."
	]

	make-decoder: [
		"Create a new bzip2 decoder handle."
	]

	write: [
		"Feed data into a bzip2 streaming codec."
		codec [handle!] "Encoder or decoder handle."
		data  [binary! any-string! none!] "Data to compress or decompress, or NONE to finish encoder output."
		/flush  "Flush encoder output (BZ_FLUSH)."
		/finish "Finish encoder stream (BZ_FINISH)."
	]

	read: [
		"Retrieve pending data from the codec buffer."
		codec [handle!]
	]
]
