#include "adaptive_hbm_unified_real_hbm_tapa.h"
#include "../../adaptive_hbm_tapa_scalable.h"
#include "../unified_adaptive_full_output/adaptive_hbm_unified_adaptive_full_output_tapa.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <gflags/gflags.h>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Key = std::pair<uint32_t, uint32_t>;

struct ReferenceValue {
	double value = 0.0;
	double abs_sum = 0.0;
	uint32_t terms = 0;
};

static double reference_tolerance(const ReferenceValue& reference) {
	const double roundoff
		= (2.0 * reference.terms + 8.0) * std::ldexp(1.0, -24);
	const double gamma = roundoff < 1.0
		? roundoff / (1.0 - roundoff) : INFINITY;
	return std::fmax(1.0e-4 + 2.0e-4 * std::fabs(reference.value),
		gamma * reference.abs_sum);
}

static ap_uint<32> raw(float value) {
	union { float f; uint32_t u; } bits;
	bits.f = value;
	return bits.u;
}

static float fp(ap_uint<32> value) {
	union { float f; uint32_t u; } bits;
	bits.u = (uint32_t)value;
	return bits.f;
}

static ap_uint<64> item(uint32_t column, float value) {
	ap_uint<64> packed = 0;
	packed.range(31, 0) = column;
	packed.range(63, 32) = raw(value);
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

static ap_uint<128> descriptor_bits(uint32_t offset, uint32_t length,
		unsigned shard, uint32_t scale_bits) {
	ap_uint<128> value = 0;
	value.range(31, 0) = offset;
	value.range(55, 32) = length;
	value.range(58, 56) = shard;
	value.range(127, 96) = scale_bits;
	return value;
}

static uint64_t field(const std::string& line, const std::string& name) {
	const size_t begin = line.find(name + "=");
	if (begin == std::string::npos)
		throw std::runtime_error("missing field " + name + " in: " + line);
	return std::stoull(line.substr(begin + name.size() + 1));
}

struct ExactTask {
	unsigned fragment = 0;
	unsigned shard = 0;
	uint32_t scale_bits = 0;
	std::vector<ap_uint<64> > numerical;
};

}  // namespace

// Focused production-top regression for ex9 fragment zero.  The default case
// preserves its source mask, per-shard command counts and product count while
// keeping the numerical values synthetic and exactly checkable.  SINGLE and
// PAIR provide controls that bypass or use one tree node, respectively.
int main(int argc, char** argv) {
	gflags::ParseCommandLineFlags(&argc, &argv, true);
	const char* bitstream = argc > 1 ? argv[1] : "";
	const char* selected = std::getenv("UNIFIED_REAL_MERGE_CASE");
	const std::string case_name = selected == nullptr ? "ex9_fragment0" : selected;
	const bool exact_fragments = case_name == "exact_fragments";
	unsigned row_count = case_name == "exact_two_rows" ? 2 : 1;

	std::array<std::vector<unsigned>, 8> lengths;
	std::vector<ExactTask> exact_tasks;
	ap_uint<8> source_mask = 0x37;
	ap_uint<8> exact_value_mask = 0xff;
	if (case_name == "single") {
		source_mask = 0x01;
		lengths[0] = {21};
	} else if (case_name == "multirun") {
		source_mask = 0x01;
		lengths[0] = {21, 21, 21, 21};
	} else if (case_name == "pair") {
		source_mask = 0x03;
		lengths[0] = {21};
		lengths[1] = {36};
	} else if (case_name == "root") {
		source_mask = 0x37;
		lengths[0] = {1};
		lengths[1] = {1};
		lengths[2] = {1};
		lengths[4] = {1};
		lengths[5] = {1};
	} else if (case_name == "root_equal") {
		source_mask = 0xff;
		for (unsigned shard = 0; shard < 8; ++shard) lengths[shard] = {1};
	} else if (case_name == "underflow") {
		source_mask = 0x01;
		lengths[0] = {1};
	} else if (case_name == "ex9_fragment0") {
		lengths[0] = {21, 21, 21, 21};
		lengths[1] = {36};
		lengths[2] = {20};
		lengths[4] = {10};
		lengths[5] = {16, 16, 16};
	} else if (case_name == "exact" || case_name == "exact_two_rows"
			|| exact_fragments) {
		if (exact_fragments) source_mask = 0xff;
		if (const char* mask = std::getenv("UNIFIED_REAL_EXACT_MASK"))
			source_mask = std::stoul(mask, nullptr, 0);
		if (const char* mask = std::getenv("UNIFIED_REAL_EXACT_VALUE_MASK"))
			exact_value_mask = std::stoul(mask, nullptr, 0);
		ap_uint<8> data_mask = source_mask;
		if (const char* mask = std::getenv("UNIFIED_REAL_EXACT_DATA_MASK"))
			data_mask = std::stoul(mask, nullptr, 0);
		const char* configured = std::getenv("UNIFIED_REAL_EXACT_DUMP");
		const std::string path = configured == nullptr
			? "u280/adaptive_hbm/unified_real_hbm_v18_dispatch_tryread_125_slr125_r2_mixed_diag_20260910/ex9_fragment0_exact_dump.log"
			: configured;
		std::ifstream input(path);
		if (!input) throw std::runtime_error("cannot open exact dump: " + path);
		std::string line;
		while (std::getline(input, line)) {
			if (line.rfind("FRAGMENT_TASK ", 0) == 0) {
				exact_tasks.push_back({});
				exact_tasks.back().fragment = field(line, "fragment");
				exact_tasks.back().shard = field(line, "shard");
				exact_tasks.back().scale_bits = field(line, "scale_bits");
			} else if (line.rfind("FRAGMENT_ITEM ", 0) == 0) {
				if (exact_tasks.empty())
					throw std::runtime_error("item precedes task in exact dump");
				ap_uint<64> numerical = 0;
				numerical.range(31, 0) = field(line, "column");
				numerical.range(63, 32) = field(line, "value_bits");
				exact_tasks.back().numerical.push_back(numerical);
			}
		}
		if (exact_tasks.empty())
			throw std::runtime_error("exact dump does not contain any tasks");
		if (const char* begin_text
				= std::getenv("UNIFIED_REAL_EXACT_FRAGMENT_BEGIN")) {
			const unsigned begin = std::stoul(begin_text, nullptr, 0);
			unsigned end = begin + 1;
			if (const char* end_text
					= std::getenv("UNIFIED_REAL_EXACT_FRAGMENT_END"))
				end = std::stoul(end_text, nullptr, 0);
			if (end <= begin)
				throw std::runtime_error("exact fragment range is empty");
			std::vector<ExactTask> selected_tasks;
			for (ExactTask& task : exact_tasks) {
				if (task.fragment < begin || task.fragment >= end) continue;
				task.fragment -= begin;
				selected_tasks.push_back(std::move(task));
			}
			exact_tasks = std::move(selected_tasks);
			if (exact_tasks.empty())
				throw std::runtime_error("exact fragment range selects no tasks");
		}
		if (exact_fragments) {
			row_count = 0;
			for (const ExactTask& task : exact_tasks)
				row_count = std::max(row_count, task.fragment + 1);
		}
		if (std::getenv("UNIFIED_REAL_EXACT_PREMERGE") != nullptr) {
			if (exact_fragments)
				throw std::runtime_error(
					"EXACT_PREMERGE is not supported with exact_fragments");
			std::array<std::map<uint32_t, float>, 8> partial;
			for (const ExactTask& task : exact_tasks) {
				for (const ap_uint<64> numerical : task.numerical) {
					const uint32_t column = numerical.range(31, 0);
					partial[task.shard][column] += fp(numerical.range(63, 32))
						* fp(task.scale_bits);
				}
			}
			exact_tasks.clear();
			for (unsigned shard = 0; shard < 8; ++shard) {
				ExactTask task;
				task.shard = shard;
				task.scale_bits = raw(1.0f);
				for (const auto& value : partial[shard])
					task.numerical.push_back(item(value.first, value.second));
				exact_tasks.push_back(std::move(task));
			}
		}
		std::vector<ExactTask> filtered;
		for (ExactTask& task : exact_tasks) {
			if (!data_mask[task.shard]) continue;
			lengths[task.shard].push_back(task.numerical.size());
			filtered.push_back(std::move(task));
		}
		exact_tasks = std::move(filtered);
		if (exact_tasks.empty())
			throw std::runtime_error("exact mask selects no tasks");
	} else {
		std::fprintf(stderr, "unknown UNIFIED_REAL_MERGE_CASE=%s\n",
			case_name.c_str());
		return 64;
	}

	std::vector<ap_uint<512> > B[8];
	std::vector<ap_uint<128> > tasks;
	std::map<Key, ReferenceValue> expected;
	std::array<std::map<Key, ReferenceValue>, 8> expected_by_shard;
	id_t product_count = 0;
	std::vector<std::array<uint32_t, 8> > row_task_counts(row_count);
	std::vector<id_t> row_product_counts(row_count, 0);
	std::vector<ap_uint<8> > row_source_masks(row_count, 0);
	std::vector<id_t> row_spans(row_count, 3363);
	if (case_name == "exact" || case_name == "exact_two_rows"
			|| exact_fragments) {
		if (exact_fragments)
			std::fill(row_spans.begin(), row_spans.end(), 1);
		std::vector<std::vector<ap_uint<128> > > row_tasks(row_count);
		const unsigned input_rows = exact_fragments ? row_count : 1;
		for (unsigned input_row = 0; input_row < input_rows; ++input_row) {
			for (unsigned shard = 0; shard < 8; ++shard) {
				for (const ExactTask& source : exact_tasks) {
					if (source.shard != shard
							|| (exact_fragments && source.fragment != input_row))
						continue;
				const uint32_t offset = B[shard].size();
				for (unsigned position = 0; position < source.numerical.size();
						position += 8) {
					ap_uint<512> packed = 0;
					for (unsigned lane = 0;
							lane < 8 && position + lane < source.numerical.size();
							++lane) {
						ap_uint<64> numerical = source.numerical[position + lane];
						if (!exact_value_mask[shard]) numerical.range(63, 32) = 0;
						packed.range(lane * 64 + 63, lane * 64) = numerical;
						const uint32_t column = numerical.range(31, 0);
						if (exact_fragments && column != UINT32_MAX)
							row_spans[input_row] = std::max(
								row_spans[input_row], (id_t)(column + 1));
						const double product
							= static_cast<double>(fp(numerical.range(63, 32)))
							* static_cast<double>(fp(source.scale_bits));
						ReferenceValue& reference
							= expected[{input_row, column}];
						reference.value += product;
						reference.abs_sum += std::fabs(product);
						++reference.terms;
						ReferenceValue& shard_reference
							= expected_by_shard[shard][{input_row, column}];
						shard_reference.value += product;
						shard_reference.abs_sum += std::fabs(product);
						++shard_reference.terms;
					}
					B[shard].push_back(packed);
				}
					row_tasks[input_row].push_back(descriptor_bits(offset,
						source.numerical.size(), shard, source.scale_bits));
					++row_task_counts[input_row][shard];
					row_product_counts[input_row] += source.numerical.size();
					row_source_masks[input_row][shard] = 1;
				}
			}
		}
		for (unsigned row = 0; row < input_rows; ++row)
			tasks.insert(tasks.end(), row_tasks[row].begin(), row_tasks[row].end());
		product_count = row_product_counts[0];
	} else {
		for (unsigned shard = 0; shard < 8; ++shard) {
			for (unsigned command = 0; command < lengths[shard].size(); ++command) {
				const unsigned length = lengths[shard][command];
				const float scale = case_name == "underflow"
					? 1.0e-30f : case_name == "root_equal"
						? (float)(1U << shard) : 1.0f + command;
				const uint32_t offset = B[shard].size();
				for (unsigned position = 0; position < length; position += 8) {
					ap_uint<512> packed = 0;
					for (unsigned lane = 0; lane < 8 && position + lane < length;
							++lane) {
						const uint32_t column = case_name == "root_equal"
							? 7 : 1000 + (position + lane) * 8 + shard;
						const float numerical = case_name == "underflow"
							? 1.0e-30f : 1.0f;
						packed.range(lane * 64 + 63, lane * 64)
							= item(column, numerical);
						const float product = numerical * scale;
						if (product != 0.0f) {
							ReferenceValue& reference = expected[{0, column}];
							reference.value += product;
							reference.abs_sum += std::fabs(product);
							++reference.terms;
						}
					}
					B[shard].push_back(packed);
				}
				tasks.push_back(descriptor(offset, length, shard, scale));
				product_count += length;
			}
		}
		row_product_counts[0] = product_count;
		row_source_masks[0] = source_mask;
		for (unsigned shard = 0; shard < 8; ++shard)
			row_task_counts[0][shard] = lengths[shard].size();
	}
	const size_t tasks_per_row = tasks.size();
	if (case_name == "exact_two_rows") {
		for (size_t task = 0; task < tasks_per_row; ++task)
			tasks.push_back(tasks[task]);
		const std::map<Key, ReferenceValue> row0_expected = expected;
		for (const auto& value : row0_expected)
			expected[{1, value.first.second}] = value.second;
		row_task_counts[1] = row_task_counts[0];
		row_product_counts[1] = row_product_counts[0];
		row_source_masks[1] = row_source_masks[0];
		row_spans[1] = row_spans[0];
	}
	// Keep near-zero references, including their absolute term sums.  Depending
	// on FP32 reduction order the RTL may either drop an exact zero or emit a
	// small residual; the comparison below treats a missing output as zero and
	// uses the retained abs_sum to bound either result.
	for (unsigned shard = 0; shard < 8; ++shard)
		if (B[shard].empty()) B[shard].resize(1);

	const std::array<id_t, 8> B_data_beats = {
		(id_t)B[0].size(), (id_t)B[1].size(), (id_t)B[2].size(),
		(id_t)B[3].size(), (id_t)B[4].size(), (id_t)B[5].size(),
		(id_t)B[6].size(), (id_t)B[7].size()};
	std::array<std::vector<ap_uint<512> >, 8> command_tail;
	std::array<uint64_t, 8> command_counts{};
	const size_t header_words = (row_count + 15) / 16;
	for (unsigned shard = 0; shard < 8; ++shard) {
		command_tail[shard].resize(header_words);
		for (unsigned row = 0; row < row_count; ++row) {
			const unsigned slot = row & 15U;
			command_tail[shard][row >> 4].range(slot * 32 + 31, slot * 32)
				= row_task_counts[row][shard];
			command_counts[shard] += row_task_counts[row][shard];
		}
		command_tail[shard].resize(header_words
			+ (command_counts[shard] + 3) / 4);
	}
	std::array<uint64_t, 8> command_cursor{};
	for (const ap_uint<128>& task : tasks) {
		const unsigned shard = (unsigned)task.range(58, 56);
		const uint64_t cursor = command_cursor[shard]++;
		command_tail[shard][header_words + (cursor >> 2)].range(
			(cursor & 3U) * 128 + 127, (cursor & 3U) * 128) = task;
	}
	for (unsigned shard = 0; shard < 8; ++shard)
		B[shard].insert(B[shard].end(), command_tail[shard].begin(),
			command_tail[shard].end());

	std::vector<ap_uint<32> > routes(row_count);
	std::vector<ap_uint<32> > masks(row_count);
	std::vector<ap_uint<64> > geometry(row_count);
	std::vector<id_t> logical_rows(row_count);
	for (unsigned row = 0; row < row_count; ++row) {
		routes[row] = (ap_uint<32>(row_product_counts[row]) << 2)
			| ADAPT_FP32_MERGE;
		masks[row] = row_source_masks[row];
		geometry[row] = (ap_uint<64>(row_spans[row]) << 32) | 0;
		logical_rows[row] = row;
	}

	const id_t kCapacity = std::max<id_t>(
		4096, static_cast<id_t>(expected.size() + row_count));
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
	id_t heavy_merge_product_threshold = 4096;
	if (const char* threshold = std::getenv("UNIFIED_REAL_HEAVY_THRESHOLD"))
		heavy_merge_product_threshold = std::stoul(threshold, nullptr, 0);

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
		B_data_beats[0], B_data_beats[1], B_data_beats[2], B_data_beats[3],
		B_data_beats[4], B_data_beats[5], B_data_beats[6], B_data_beats[7],
		(id_t)row_count, heavy_merge_product_threshold,
		kCapacity, kCapacity, kCapacity,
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

	unsigned total_items = 0;
	unsigned total_eors = 0;
	for (unsigned port = 0; port < 4; ++port) {
		if (port_stats[port][3] != 0) {
			std::fprintf(stderr,
				"MERGE_REGRESSION output overflow port=%u flag=%u\n",
				port, (unsigned)port_stats[port][3]);
			return 1;
		}
		total_items += port_stats[port][1];
		total_eors += port_stats[port][2];
	}
	// FP32 reduction order may turn a cancellation into either an exact zero or
	// a tiny representable value.  Report that cardinality difference here, but
	// let the value comparison below decide whether it is numerically material.
	if (total_items != expected.size()) {
		std::fprintf(stderr,
			"MERGE_REGRESSION reference-cardinality items=%u expected=%zu\n",
			total_items, expected.size());
	}
	if (total_eors != row_count
			|| completion_stats[0] != 0 || completion_stats[1] != 2
			|| scheduler_stats[0] != row_count
			|| scheduler_stats[1] != row_count
			|| scheduler_stats[2] != row_count) {
		std::fprintf(stderr,
			"MERGE_REGRESSION totals items=%u/%zu eors=%u scheduler=(%u,%u,%u) completion=(%u,%u)\n",
			total_items, expected.size(), total_eors,
			(unsigned)scheduler_stats[0], (unsigned)scheduler_stats[1],
			(unsigned)scheduler_stats[2], (unsigned)completion_stats[0],
			(unsigned)completion_stats[1]);
		return 2;
	}

	std::map<Key, float> observed;
	unsigned consumed[4] = {};
	for (unsigned word = 0; word < meta_stats[0]; ++word) {
		for (unsigned slot = 0; slot < 4; ++slot) {
			const ap_uint<128> record
				= metadata[word].range(slot * 128 + 127, slot * 128);
			if (!record[127]) continue;
			const unsigned valid = record.range(67, 64);
			const unsigned port = record.range(81, 80);
			const uint32_t row = record.range(31, 0);
			if (record.range(79, 78) != 0 || port > 3) return 3;
			if (valid == 0) continue;
			const ap_uint<512> data = output[port][consumed[port]++];
			for (unsigned lane = 0; lane < valid; ++lane) {
				const ap_uint<64> value
					= data.range(lane * 64 + 63, lane * 64);
				observed[{row, (uint32_t)value.range(31, 0)}]
					= fp(value.range(63, 32));
			}
		}
	}
	const bool duplicate_output = observed.size() != total_items;
	if (duplicate_output)
		std::fprintf(stderr,
			"MERGE_REGRESSION duplicate-output items=%u unique=%zu\n",
			total_items, observed.size());
	if (observed.size() != expected.size())
		std::fprintf(stderr,
			"MERGE_REGRESSION reference-cardinality unique=%zu expected=%zu\n",
			observed.size(), expected.size());
	unsigned mismatch_count = 0;
	auto want = expected.begin();
	auto got = observed.begin();
	while (want != expected.end() || got != observed.end()) {
		const Key max_key = {UINT32_MAX, UINT32_MAX};
		const Key want_key = want == expected.end() ? max_key : want->first;
		const Key got_key = got == observed.end() ? max_key : got->first;
		double expected_value = 0.0;
		double abs_sum = 0.0;
		uint32_t terms = 0;
		double actual_value = 0.0;
		if (want_key <= got_key) {
			expected_value = want->second.value;
			abs_sum = want->second.abs_sum;
			terms = want->second.terms;
		}
		if (got_key <= want_key) actual_value = got->second;
		ReferenceValue comparison_reference;
		comparison_reference.value = expected_value;
		comparison_reference.abs_sum = abs_sum;
		comparison_reference.terms = terms;
		const double tolerance = reference_tolerance(comparison_reference);
		const double delta = actual_value - expected_value;
		if (!std::isfinite(actual_value) || std::fabs(delta) > tolerance) {
			const Key key = want_key < got_key ? want_key : got_key;
			double left = 0.0;
			double right = 0.0;
			double shard_value[8] = {};
			for (unsigned shard = 0; shard < 8; ++shard) {
				const auto part = expected_by_shard[shard].find(key);
				if (part == expected_by_shard[shard].end()) continue;
				shard_value[shard] = part->second.value;
				if (shard < 4) left += part->second.value;
				else right += part->second.value;
			}
			std::fprintf(stderr,
				"MERGE_REGRESSION mismatch row=%u column=%u expected=%g got=%g delta=%g tolerance=%g abs_sum=%g terms=%u left=%g right=%g shards=[%g,%g,%g,%g,%g,%g,%g,%g]\n",
				key.first, key.second, expected_value, actual_value, delta,
				tolerance, abs_sum, terms, left, right,
				shard_value[0], shard_value[1], shard_value[2], shard_value[3],
				shard_value[4], shard_value[5], shard_value[6], shard_value[7]);
			if (++mismatch_count >= 32) break;
		}
		if (want_key <= got_key) ++want;
		if (got_key <= want_key) ++got;
	}
	if (duplicate_output || mismatch_count != 0)
		return 5;

	std::printf("UNIFIED_REAL_HBM_MERGE_REGRESSION: PASS case=%s rows=%u mask=0x%02x tasks=%zu products_per_row=%u nnz=%zu\n",
		case_name.c_str(), row_count, (unsigned)source_mask, tasks.size(),
		(unsigned)product_count, expected.size());
	return 0;
}
