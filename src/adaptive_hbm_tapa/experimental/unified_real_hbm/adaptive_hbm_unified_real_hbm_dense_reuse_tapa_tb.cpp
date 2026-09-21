#include "adaptive_hbm_unified_real_hbm_tapa.h"
#include "../../adaptive_hbm_tapa_scalable.h"
#include "../unified_adaptive_full_output/adaptive_hbm_unified_adaptive_full_output_tapa.h"

#include <array>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

static ap_uint<32> raw(float value) {
	union { float f; uint32_t u; } bits;
	bits.f = value;
	return bits.u;
}

static ap_uint<64> item(uint32_t column, float value) {
	ap_uint<64> packed = 0;
	packed.range(31, 0) = column;
	packed.range(63, 32) = raw(value);
	return packed;
}

static ap_uint<512> beat(uint32_t column, float value) {
	ap_uint<512> packed = 0;
	packed.range(63, 0) = item(column, value);
	return packed;
}

static ap_uint<128> descriptor(uint32_t offset, uint32_t length,
		unsigned shard, float scale) {
	ap_uint<128> value = 0;
	value.range(31, 0) = offset;
	value.range(55, 32) = length;
	value.range(58, 56) = shard;
	value.range(127, 96) = raw(scale);
	return value;
}

}  // namespace

// Production-top regression for the first physical DENSE-slot reuse.  Two
// rows occupy slots 0 and 1; the third row must wait for a post-output
// completion and then reuse one slot without deadlock or loss.
int main(int argc, char** argv) {
	const char* bitstream = argc > 1 ? argv[1] : "";
	const bool wide_second = std::getenv("UNIFIED_REAL_WIDE_SECOND") != nullptr;
	const bool consecutive_wide
		= std::getenv("UNIFIED_REAL_CONSECUTIVE_WIDE") != nullptr;
	const unsigned row_count = consecutive_wide ? 2 : 3;
	std::vector<ap_uint<512> > B[8];
	std::vector<ap_uint<128> > tasks;
	std::vector<id_t> row_ptr = {0};
	std::vector<ap_uint<32> > routes;
	std::vector<ap_uint<32> > masks;
	std::vector<ap_uint<64> > geometry;
	std::vector<id_t> logical_rows;

	for (unsigned row = 0; row < row_count; ++row) {
		const unsigned shard = row;
		const uint32_t offset = B[shard].size();
		B[shard].push_back(beat(row, 1.0f));
		tasks.push_back(descriptor(offset, 1, shard, 1.0f));
		row_ptr.push_back(tasks.size());
		routes.push_back((ap_uint<32>(1) << 2) | ADAPT_FP32_DENSE);
		masks.push_back(ap_uint<32>(1) << shard);
		const id_t span = consecutive_wide || (wide_second && row == 1)
			? 65536 : 8;
		geometry.push_back((ap_uint<64>(span) << 32) | 0);
		logical_rows.push_back(row);
	}
	for (unsigned shard = 0; shard < 8; ++shard)
		if (B[shard].empty()) B[shard].resize(1);

	// Use the production v17 ABI: each HBM shard stores its own descriptor
	// counts/list after the numerical B beats.  This keeps the regression
	// identical to the board path and, crucially, exercises a third dispatch
	// that can issue only after one of the two DENSE slots is completed.
	const std::array<id_t, 8> B_data_beats = {
		(id_t)B[0].size(), (id_t)B[1].size(), (id_t)B[2].size(),
		(id_t)B[3].size(), (id_t)B[4].size(), (id_t)B[5].size(),
		(id_t)B[6].size(), (id_t)B[7].size()};
	const size_t header_words = (routes.size() + 15) / 16;
	std::array<std::vector<ap_uint<512> >, 8> command_tail;
	std::array<uint64_t, 8> command_counts{};
	for (unsigned shard = 0; shard < 8; ++shard)
		command_tail[shard].resize(header_words);
	for (size_t fragment = 0; fragment < routes.size(); ++fragment) {
		std::array<uint32_t, 8> counts{};
		for (id_t task = row_ptr[fragment]; task < row_ptr[fragment + 1]; ++task)
			++counts[(unsigned)tasks[task].range(58, 56)];
		for (unsigned shard = 0; shard < 8; ++shard) {
			const unsigned slot = fragment & 15U;
			command_tail[shard][fragment >> 4].range(
				slot * 32 + 31, slot * 32) = counts[shard];
			command_counts[shard] += counts[shard];
		}
	}
	for (unsigned shard = 0; shard < 8; ++shard)
		command_tail[shard].resize(header_words
			+ (command_counts[shard] + 3) / 4);
	std::array<uint64_t, 8> command_cursor{};
	for (size_t fragment = 0; fragment < routes.size(); ++fragment) {
		for (id_t task = row_ptr[fragment]; task < row_ptr[fragment + 1]; ++task) {
			const unsigned shard = (unsigned)tasks[task].range(58, 56);
			const uint64_t cursor = command_cursor[shard]++;
			command_tail[shard][header_words + (cursor >> 2)].range(
				(cursor & 3U) * 128 + 127, (cursor & 3U) * 128) = tasks[task];
		}
	}
	for (unsigned shard = 0; shard < 8; ++shard)
		B[shard].insert(B[shard].end(), command_tail[shard].begin(),
			command_tail[shard].end());

	constexpr id_t kCapacity = 64;
	std::vector<ap_uint<512> > output[4];
	std::vector<id_t> port_stats[4];
	for (unsigned port = 0; port < 4; ++port) {
		output[port].resize(kCapacity);
		port_stats[port].resize(4);
	}
	std::vector<ap_uint<512> > metadata(kCapacity);
	std::vector<ap_uint<64> > completions(kCapacity);
	std::vector<id_t> meta_stats(4), completion_stats(2), scheduler_stats(16);
	std::vector<id_t> dense_stats(12), heavy_stats(8);

	tapa::invoke(adaptive_hbm_unified_real_hbm_tapa, bitstream,
		tapa::read_only_mmap<const ap_uint<32> >(routes),
		tapa::read_only_mmap<const ap_uint<32> >(masks),
		tapa::read_only_mmap<const ap_uint<64> >(geometry),
		tapa::read_only_mmap<const id_t>(logical_rows),
		tapa::read_only_mmap<const ap_uint<512> >(B[0]),
		tapa::read_only_mmap<const ap_uint<512> >(B[1]),
		tapa::read_only_mmap<const ap_uint<512> >(B[2]),
		tapa::read_only_mmap<const ap_uint<512> >(B[3]),
		tapa::read_only_mmap<const ap_uint<512> >(B[4]),
		tapa::read_only_mmap<const ap_uint<512> >(B[5]),
		tapa::read_only_mmap<const ap_uint<512> >(B[6]),
		tapa::read_only_mmap<const ap_uint<512> >(B[7]),
		B_data_beats[0], B_data_beats[1], B_data_beats[2],
		B_data_beats[3], B_data_beats[4], B_data_beats[5],
		B_data_beats[6], B_data_beats[7],
		(id_t)row_count, (id_t)4096, kCapacity, kCapacity, kCapacity,
		tapa::write_only_mmap<ap_uint<512> >(output[0]),
		tapa::write_only_mmap<ap_uint<512> >(output[1]),
		tapa::write_only_mmap<ap_uint<512> >(output[2]),
		tapa::write_only_mmap<ap_uint<512> >(output[3]),
		tapa::write_only_mmap<ap_uint<512> >(metadata),
		tapa::write_only_mmap<ap_uint<64> >(completions),
		tapa::write_only_mmap<id_t>(port_stats[0]),
		tapa::write_only_mmap<id_t>(port_stats[1]),
		tapa::write_only_mmap<id_t>(port_stats[2]),
		tapa::write_only_mmap<id_t>(port_stats[3]),
		tapa::write_only_mmap<id_t>(meta_stats),
		tapa::write_only_mmap<id_t>(completion_stats),
		tapa::write_only_mmap<id_t>(scheduler_stats),
		tapa::write_only_mmap<id_t>(dense_stats),
		tapa::write_only_mmap<id_t>(heavy_stats));

	unsigned items = 0;
	unsigned eors = 0;
	for (unsigned port = 0; port < 4; ++port) {
		if (port_stats[port][3] != 0) return 1;
		items += port_stats[port][1];
		eors += port_stats[port][2];
	}
	const unsigned wide_rows = consecutive_wide ? row_count
		: (wide_second ? 1U : 0U);
	const unsigned expected_eors = row_count + wide_rows;
	if (items != row_count || eors != expected_eors
			|| completion_stats[0] != 0 || completion_stats[1] != 2) {
		std::fprintf(stderr,
			"DENSE_REUSE_CHECK2 items=%u eors=%u completion=(%u,%u)\n",
			items, eors, (unsigned)completion_stats[0],
			(unsigned)completion_stats[1]);
		return 2;
	}
	if (scheduler_stats[0] != row_count || scheduler_stats[1] != row_count
			|| scheduler_stats[3] != row_count || scheduler_stats[6] != 2) {
		std::fprintf(stderr,
			"DENSE_REUSE_CHECK3 accepted=%u completed=%u dense=%u peak=%u\n",
			(unsigned)scheduler_stats[0], (unsigned)scheduler_stats[1],
			(unsigned)scheduler_stats[3], (unsigned)scheduler_stats[6]);
		return 3;
	}
	const unsigned expected_physical_dense_rows = row_count + wide_rows;
	if (dense_stats[0] + dense_stats[6] != expected_physical_dense_rows
			|| dense_stats[5] != 0 || dense_stats[11] != 0) {
		std::fprintf(stderr,
			"DENSE_REUSE_CHECK4 engine_rows=(%u,%u) errors=(%u,%u) "
			"expected=%u\n", (unsigned)dense_stats[0],
			(unsigned)dense_stats[6], (unsigned)dense_stats[5],
			(unsigned)dense_stats[11], expected_physical_dense_rows);
		return 4;
	}

	std::printf("UNIFIED_REAL_HBM_DENSE_REUSE: PASS rows=%u slots=2 "
		"slot_reuse=1 wide_second=%u consecutive_wide=%u items=%u "
		"embedded_commands=1 trace_disabled=1\n", row_count, wide_second,
		consecutive_wide, items);
	return 0;
}
