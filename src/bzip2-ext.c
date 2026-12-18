//   ____  __   __        ______        __
//  / __ \/ /__/ /__ ___ /_  __/__ ____/ /
// / /_/ / / _  / -_|_-<_ / / / -_) __/ _ \
// \____/_/\_,_/\__/___(@)_/  \__/\__/_// /
//  ~~~ oldes.huhuman at gmail.com ~~~ /_/
//
// Project: Rebol/Bzip2 extension
// SPDX-License-Identifier: MIT
// =============================================================================
// Initialization of the Bzip2 extension.
//
//   REB_EXT defined ... standalone bzip2-x64.rebx
//   REB_EXT absent .... compiled into the host
//
// One-time setup lives in Bzip2_Init(), called from the generated `_init`
// command when the module body evaluates - not from the entry points, so
// that `Options: [delay]` can postpone it until the module is imported.
//
// The entry points themselves (RX_Init, RX_Quit, RX_Abi, RX_Call of the
// library build, OS_Init_Ext_Bzip2 of the embedded one) are generated into
// gen-bzip2.c.
//

#include "gen-bzip2.h"

// Symbols of the registered handle types. Declared in the generated header
// (from the spec's `c-header:`), defined here.
REBCNT Handle_Bzip2Encoder = 0;
REBCNT Handle_Bzip2Decoder = 0;


// Registers the encoder/decoder handle types and the "bzip2" de/compression
// method.
//
// Returns plain TRUE/FALSE, NOT an RXR_* code: RXR_FALSE is 3, which is
// truthy in C. The generated handler raises an error on FALSE, so the import
// fails.
int Bzip2_Init(void) {
	REBHSP spec;

	// Both types hold just a pointer to Bzip2StreamCtx and share the
	// callbacks. They have no path-accessible fields, so get_path and
	// set_path stay NULL.
	CLEARS(&spec);
	spec.size  = sizeof(void*);
	spec.flags = HANDLE_REQUIRES_HOB_ON_FREE;
	spec.free  = Bzip2Handle_free;
	spec.mold  = Bzip2Handle_mold;

	Handle_Bzip2Encoder = RL_REGISTER_HANDLE_SPEC(cb_cast("bzip2-encoder"), &spec, sizeof(spec));
	if (!IS_HANDLE_REGISTERED(Handle_Bzip2Encoder)) return FALSE;

	Handle_Bzip2Decoder = RL_REGISTER_HANDLE_SPEC(cb_cast("bzip2-decoder"), &spec, sizeof(spec));
	if (!IS_HANDLE_REGISTERED(Handle_Bzip2Decoder)) return FALSE;

	if (!RL_REGISTER_COMPRESS_METHOD(cb_cast("bzip2"), CompressBzip2, DecompressBzip2)) return FALSE;

	return TRUE;
}
