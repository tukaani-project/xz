// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_bcj_exact_size.c
/// \brief      Tests BCJ decoding when the output size is known
///
/// These tests fail with XZ Utils 5.0.3 and earlier.
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


static void
test_exact_size(void)
{
#if !defined(HAVE_ENCODERS) || !defined(HAVE_DECODERS)
	assert_skip("Encoder or decoder support disabled");
#else
	if (!lzma_filter_encoder_is_supported(LZMA_FILTER_POWERPC)
			|| !lzma_filter_decoder_is_supported(
				LZMA_FILTER_POWERPC))
		assert_skip("PowerPC BCJ encoder and/or decoder "
				"is disabled");

	// Something to be compressed
	const uint8_t in[16] = "0123456789ABCDE";

	// in[] after compression
	uint8_t compressed[1024];
	size_t compressed_size = 0;

	// Output buffer for decompressing compressed[]
	uint8_t out[sizeof(in)];

	// Compress with PowerPC BCJ and LZMA2. PowerPC BCJ is used because
	// it has fixed 4-byte alignment which makes triggering the potential
	// bug easy.
	lzma_options_lzma opt_lzma2;
	assert_false(lzma_lzma_preset(&opt_lzma2, 0));

	lzma_filter filters[3] = {
		{ .id = LZMA_FILTER_POWERPC, .options = NULL },
		{ .id = LZMA_FILTER_LZMA2, .options = &opt_lzma2 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	assert_lzma_ret(lzma_stream_buffer_encode(
			filters, LZMA_CHECK_CRC32, NULL,
			in, sizeof(in),
			compressed, &compressed_size, sizeof(compressed)),
		LZMA_OK);

	// Decompress so that we won't give more output space than
	// the Stream will need.
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_stream_decoder(&strm, 10 << 20, 0), LZMA_OK);

	strm.next_in = compressed;
	strm.next_out = out;

	while (true) {
		if (strm.total_in < compressed_size)
			strm.avail_in = 1;

		const lzma_ret ret = lzma_code(&strm, LZMA_RUN);
		if (ret == LZMA_STREAM_END) {
			assert_uint_eq(strm.total_in, compressed_size);
			assert_uint_eq(strm.total_out, sizeof(in));
			lzma_end(&strm);
			return;
		}

		assert_lzma_ret(ret, LZMA_OK);

		if (strm.total_out < sizeof(in))
			strm.avail_out = 1;
	}
#endif
}


static void
test_empty_block(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	if (!lzma_filter_decoder_is_supported(LZMA_FILTER_POWERPC))
		assert_skip("PowerPC BCJ decoder is disabled");

	// An empty file with one Block using PowerPC BCJ and LZMA2.
	size_t in_size;
	uint8_t *empty_bcj_lzma2 = tuktest_file_from_srcdir(
			"files/good-1-empty-bcj-lzma2.xz", &in_size);

	// Decompress without giving any output space.
	uint64_t memlimit = 1 << 20;
	uint8_t out[1];
	size_t in_pos = 0;
	size_t out_pos = 0;
	assert_lzma_ret(lzma_stream_buffer_decode(&memlimit, 0, NULL,
			empty_bcj_lzma2, &in_pos, in_size, out, &out_pos, 0),
		LZMA_OK);
	assert_uint_eq(in_pos, in_size);
	assert_uint_eq(out_pos, 0);
#endif
}


static void
test_block_buffer_decode_bcj(void)
{
#if !defined(HAVE_ENCODERS) || !defined(HAVE_DECODERS)
	assert_skip("Encoder or decoder support disabled");
#else
	if (!lzma_filter_encoder_is_supported(LZMA_FILTER_IA64)
			|| !lzma_filter_decoder_is_supported(
				LZMA_FILTER_IA64)
			|| !lzma_filter_encoder_is_supported(LZMA_FILTER_LZMA2)
			|| !lzma_filter_decoder_is_supported(
				LZMA_FILTER_LZMA2))
		assert_skip("IA64 BCJ or LZMA2 encoder/decoder is disabled");

	lzma_options_lzma opt_lzma2;
	assert_false(lzma_lzma_preset(&opt_lzma2, 0));

	lzma_filter filters[3] = {
		{ .id = LZMA_FILTER_IA64, .options = NULL },
		{ .id = LZMA_FILTER_LZMA2, .options = &opt_lzma2 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	// Encode a Block with LZMA_CHECK_NONE whose compressed payload size
	// is a multiple of four (no Block Padding). With IA64 BCJ, decoding
	// into an output buffer that is 1 byte too small consumes all input
	// (including the LZMA2 0x00 end marker) into the BCJ internal buffer
	// while filling the output buffer. lzma_block_buffer_decode() must
	// return LZMA_BUF_ERROR rather than LZMA_DATA_ERROR.
	uint8_t in[24];
	for (size_t i = 0; i < sizeof(in); ++i)
		in[i] = (uint8_t)((i * 53 + 17) & 0xFF);

	lzma_block enc_block = {
		.version = 0,
		.check = LZMA_CHECK_NONE,
		.filters = filters,
	};

	uint8_t enc[256];
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_block_encoder(&strm, &enc_block), LZMA_OK);
	strm.next_in = in;
	strm.avail_in = sizeof(in);
	strm.next_out = enc;
	strm.avail_out = sizeof(enc);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t enc_size = (size_t)strm.total_out;
	lzma_end(&strm);

	// Verify this test case exercises the zero-padding boundary.
	assert_uint_eq(enc_block.compressed_size & 3, 0);
	assert_uint_eq(enc_size, enc_block.compressed_size);

	// Too-small output buffer with unknown sizes: must return
	// LZMA_BUF_ERROR and preserve positions and block sizes.
	lzma_block dec_block = {
		.version = 0,
		.check = LZMA_CHECK_NONE,
		.compressed_size = LZMA_VLI_UNKNOWN,
		.uncompressed_size = LZMA_VLI_UNKNOWN,
		.filters = filters,
	};
	assert_lzma_ret(lzma_block_header_size(&dec_block), LZMA_OK);

	uint8_t out[sizeof(in)];
	size_t in_pos = 0;
	size_t out_pos = 0;
	assert_lzma_ret(lzma_block_buffer_decode(&dec_block, NULL,
			enc, &in_pos, enc_size, out, &out_pos,
			sizeof(in) - 1), LZMA_BUF_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);
	assert_uint_eq(dec_block.compressed_size, LZMA_VLI_UNKNOWN);
	assert_uint_eq(dec_block.uncompressed_size, LZMA_VLI_UNKNOWN);

	// Truncated input with exact output buffer: must return
	// LZMA_DATA_ERROR and preserve positions and block sizes.
	assert_lzma_ret(lzma_block_buffer_decode(&dec_block, NULL,
			enc, &in_pos, enc_size - 1, out, &out_pos,
			sizeof(in)), LZMA_DATA_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);
	assert_uint_eq(dec_block.compressed_size, LZMA_VLI_UNKNOWN);
	assert_uint_eq(dec_block.uncompressed_size, LZMA_VLI_UNKNOWN);

	// Exact-size output buffer: must succeed cleanly.
	assert_lzma_ret(lzma_block_buffer_decode(&dec_block, NULL,
			enc, &in_pos, enc_size, out, &out_pos,
			sizeof(in)), LZMA_OK);
	assert_uint_eq(in_pos, enc_size);
	assert_uint_eq(out_pos, sizeof(in));
	assert_array_eq(out, in, sizeof(in));
	assert_uint_eq(dec_block.compressed_size, enc_block.compressed_size);
	assert_uint_eq(dec_block.uncompressed_size, sizeof(in));

	// Repeat too-small output buffer test with known sizes in *block.
	in_pos = 0;
	out_pos = 0;
	assert_lzma_ret(lzma_block_buffer_decode(&dec_block, NULL,
			enc, &in_pos, enc_size, out, &out_pos,
			sizeof(in) - 1), LZMA_BUF_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);
#endif
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

	tuktest_run(test_exact_size);
	tuktest_run(test_empty_block);
	tuktest_run(test_block_buffer_decode_bcj);

	return tuktest_end();
}
