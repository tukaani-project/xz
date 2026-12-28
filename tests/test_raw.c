// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_raw.c
/// \brief      Test raw encoding and decoding
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


// Before the commit
// "liblzma: Silence Valgrind and -fsanitize=memory with a preset dictionary":
// This can fail with -fsanitize=memory or with Valgrind due to the use of
// an uninitialized value. The uninitialized value was eventually ignored,
// so the sanitizer and Valgrind errors were the only real problem.
static void
test_preset_dict(void)
{
#if !defined(HAVE_ENCODERS) || !defined(HAVE_DECODERS)
	assert_skip("Encoder or decoder support disabled");
#else
	static const uint8_t preset_dict[] = { 1, 2, 3, 4, 1, 2, 3, 4 };

	static const uint8_t in[16] = { 1, 2, 3, 4,  1, 2, 3, 4,
					9, 0, 0, 0,  0, 0, 0, 0 };
	uint8_t encoded[128];
	uint8_t decoded[16];

	lzma_options_lzma opt_lzma2;
	assert_false(lzma_lzma_preset(&opt_lzma2, 4));

	opt_lzma2.dict_size = 4096;
	opt_lzma2.nice_len = 4;

	opt_lzma2.preset_dict = preset_dict;
	opt_lzma2.preset_dict_size = sizeof(preset_dict);

	lzma_filter filters[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt_lzma2 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	size_t enc_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			encoded, &enc_size, sizeof(encoded)), LZMA_OK);
	assert_uint(enc_size, >, 0);
	assert_uint(enc_size, <=, sizeof(encoded));

	size_t in_pos = 0;
	size_t dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			encoded, &in_pos, enc_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_OK);
	assert_uint_eq(in_pos, enc_size);
	assert_uint_eq(dec_size, sizeof(in));
	assert_array_eq(in, decoded, sizeof(in));

	// Decoding without a preset dictionary will fail because the raw
	// LZMA2 stream doesn't start with a dictionary reset.
	opt_lzma2.preset_dict = NULL;
	opt_lzma2.preset_dict_size = 0;
	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			encoded, &in_pos, enc_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_DATA_ERROR);
#endif
}


#ifdef HAVE_DECODER_LZMA1
// A custom allocator isn't required to return zeroed memory.
static void *
nonzeroed_alloc(void *opaque, size_t nmemb, size_t size)
{
	(void)opaque;

	void *ptr = malloc(nmemb * size);
	if (ptr != NULL)
		memset(ptr, 0xFF, nmemb * size);

	return ptr;
}


static void
nonzeroed_free(void *opaque, void *ptr)
{
	(void)opaque;
	free(ptr);
	return;
}


static const lzma_allocator nonzeroed_allocator = {
	&nonzeroed_alloc, &nonzeroed_free, NULL
};
#endif


// lzma_properties_decode() is used with LZMA_FILTER_LZMA1EXT too but Filter
// Properties cannot tell the uncompressed size. The members that only
// LZMA_FILTER_LZMA1EXT reads have to be initialized to mean an unknown size,
// that is, the behavior has to match LZMA_FILTER_LZMA1.
static void
test_lzma1ext_props_decode(void)
{
#ifndef HAVE_DECODER_LZMA1
	assert_skip("LZMA1 decoder support disabled");
#else
	// lc = 3, lp = 0, pb = 2, and dictionary size of 1 MiB.
	static const uint8_t props[5] = { 0x5D, 0x00, 0x00, 0x10, 0x00 };

	lzma_filter filters[2] = {
		{ .id = LZMA_FILTER_LZMA1EXT, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	assert_lzma_ret(lzma_properties_decode(&filters[0],
			&nonzeroed_allocator, props, sizeof(props)), LZMA_OK);

	const lzma_options_lzma *opt = filters[0].options;
	assert_uint_eq(opt->ext_flags, 0);
	assert_uint_eq(opt->ext_size_low, UINT32_MAX);
	assert_uint_eq(opt->ext_size_high, UINT32_MAX);

	// With uninitialized ext_flags this can fail with
	// LZMA_OPTIONS_ERROR.
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_raw_decoder(&strm, filters), LZMA_OK);
	lzma_end(&strm);

	lzma_filters_free(filters, &nonzeroed_allocator);
#endif
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);
	tuktest_run(test_preset_dict);
	tuktest_run(test_lzma1ext_props_decode);
	return tuktest_end();
}
