// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       simple_encoder.c
/// \brief      Properties encoder for simple filters
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "simple_encoder.h"


static uint64_t
simple_memusage(const void *options, uint32_t alignment)
{
	const lzma_options_bcj *const opt = options;

	// The start offset must be aligned the same way as in
	// lzma_simple_coder_init(). Validating it here makes
	// lzma_raw_encoder_memusage() reject invalid options, which
	// in turn makes the multithreaded Stream encoder reject them
	// at initialization and in lzma_filters_update() instead of
	// failing in a worker thread after input has been consumed.
	if (opt != NULL && (opt->start_offset & (alignment - 1)) != 0)
		return UINT64_MAX;

	// Same estimate as for filters without a memusage function
	// in lzma_raw_coder_memusage().
	return 1024;
}


extern uint64_t
lzma_simple_memusage_align2(const void *options)
{
	return simple_memusage(options, 2);
}


extern uint64_t
lzma_simple_memusage_align4(const void *options)
{
	return simple_memusage(options, 4);
}


extern uint64_t
lzma_simple_memusage_align16(const void *options)
{
	return simple_memusage(options, 16);
}


extern lzma_ret
lzma_simple_props_size(uint32_t *size, const void *options)
{
	const lzma_options_bcj *const opt = options;
	*size = (opt == NULL || opt->start_offset == 0) ? 0 : 4;
	return LZMA_OK;
}


extern lzma_ret
lzma_simple_props_encode(const void *options, uint8_t *out)
{
	const lzma_options_bcj *const opt = options;

	// The default start offset is zero, so we don't need to store any
	// options unless the start offset is non-zero.
	if (opt == NULL || opt->start_offset == 0)
		return LZMA_OK;

	write32le(out, opt->start_offset);

	return LZMA_OK;
}
