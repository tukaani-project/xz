// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       block_buffer_decoder.c
/// \brief      Single-call .xz Block decoder
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "block_decoder.h"


extern LZMA_API(lzma_ret)
lzma_block_buffer_decode(lzma_block *block, const lzma_allocator *allocator,
		const uint8_t *in, size_t *in_pos, size_t in_size,
		uint8_t *out, size_t *out_pos, size_t out_size)
{
	if (in_pos == NULL || (in == NULL && *in_pos != in_size)
			|| *in_pos > in_size || out_pos == NULL
			|| (out == NULL && *out_pos != out_size)
			|| *out_pos > out_size)
		return LZMA_PROG_ERROR;

	// Initialize the Block decoder.
	lzma_next_coder block_decoder = LZMA_NEXT_CODER_INIT;
	lzma_ret ret = lzma_block_decoder_init(
			&block_decoder, allocator, block);

	if (ret == LZMA_OK) {
		// Save the positions and sizes so that we can restore them
		// in case an error occurs.
		const size_t in_start = *in_pos;
		const size_t out_start = *out_pos;
		const lzma_vli orig_compressed_size = block->compressed_size;
		const lzma_vli orig_uncompressed_size
				= block->uncompressed_size;

		// Do the actual decoding.
		ret = block_decoder.code(block_decoder.coder, allocator,
				in, in_pos, in_size, out, out_pos, out_size,
				LZMA_FINISH);

		if (ret == LZMA_STREAM_END) {
			ret = LZMA_OK;
		} else {
			if (ret == LZMA_OK) {
				// Either the input was truncated or the
				// output buffer was too small.
				assert(*in_pos == in_size
						|| *out_pos == out_size);

				if (*in_pos != in_size) {
					// Since input wasn't consumed
					// completely, the output buffer
					// became full and is too small.
					ret = LZMA_BUF_ERROR;

				} else if (*out_pos != out_size) {
					// Since output didn't become full,
					// the input has to be truncated.
					ret = LZMA_DATA_ERROR;

				} else {
					// All the input was consumed and
					// output buffer is full. Some filters
					// (e.g. BCJ) buffer data internally
					// and can consume the end of the
					// Block (when Check is LZMA_CHECK_NONE
					// and there is no Block Padding) while
					// still holding output bytes. Try
					// decoding one more byte to tell apart
					// a completed Block, a too small
					// output buffer, and corrupt or
					// truncated input.
					uint8_t tmp[1];
					size_t tmp_pos = 0;
					const lzma_ret tmp_ret
							= block_decoder.code(
							block_decoder.coder,
							allocator,
							in, in_pos, in_size,
							tmp, &tmp_pos, 1,
							LZMA_FINISH);

					if (tmp_ret == LZMA_STREAM_END
							&& tmp_pos == 0) {
						ret = LZMA_OK;
					} else if (tmp_ret != LZMA_OK
							&& tmp_ret
							!= LZMA_STREAM_END) {
						ret = tmp_ret;
					} else if (tmp_pos == 1) {
						ret = LZMA_BUF_ERROR;
					} else {
						ret = LZMA_DATA_ERROR;
					}
				}
			}

			if (ret != LZMA_OK) {
				// Restore the positions and sizes.
				*in_pos = in_start;
				*out_pos = out_start;
				block->compressed_size = orig_compressed_size;
				block->uncompressed_size
						= orig_uncompressed_size;
			}
		}
	}

	// Free the decoder memory. This needs to be done even if
	// initialization fails, because the internal API doesn't
	// require the initialization function to free its memory on error.
	lzma_next_end(&block_decoder, allocator);

	return ret;
}
