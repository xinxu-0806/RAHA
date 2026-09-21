// Internal persistent MERGE fabric for adaptive_hbm_tapa_scalable_windowed.cpp.
//
// This file is intentionally included after the unified packet types and FP32
// helpers have been declared.  It is not a third Host-visible algorithm.  It
// replaces the former single global min-column selector inside MERGE/DIRECT:
// ordinary rows occupy one of eight row-context roots, while a heavy row is
// hash-partitioned over all eight roots.  Every numerical stream carries an
// explicit row tag and every row ends with an EOR token containing the source
// product count and protocol status.

struct TapaBankedMergeItem {
	id_t row;
	ap_uint<16> col;
	ap_uint<32> value;
	id_t products;
	ap_uint<2> errors;
	ap_uint<3> destination;
	bool eor;
	bool heavy;
	bool broadcast;
	bool last;
};

using TapaBankedMergeStream = hls::stream<TapaBankedMergeItem>;

struct TapaMergeSparsePacket {
	id_t row;
	ap_uint<512> items;
	ap_uint<8> mask;
	id_t products;
	ap_uint<2> errors;
	bool eor;
	bool heavy;
	bool last;
};

struct TapaMergeCompactPacket {
	id_t row;
	ap_uint<512> items;
	ap_uint<4> count;
	id_t products;
	ap_uint<2> errors;
	bool eor;
	bool heavy;
	bool last;
};

using TapaMergeSparseStream = hls::stream<TapaMergeSparsePacket>;
using TapaMergeCompactStream = hls::stream<TapaMergeCompactPacket>;

static ap_uint<3> tapa_merge_hash(ap_uint<16> col) {
#pragma HLS INLINE
	return (col ^ (col >> 3) ^ (col >> 6)) & 7;
}

static bool tapa_merge_same_key(const TapaBankedMergeItem& lhs,
		const TapaBankedMergeItem& rhs) {
#pragma HLS INLINE
	return lhs.row == rhs.row && lhs.eor == rhs.eor
		&& lhs.col == rhs.col && lhs.destination == rhs.destination;
}

static ap_uint<52> tapa_merge_item_key(const TapaBankedMergeItem& item) {
#pragma HLS INLINE
	return ((ap_uint<52>)item.row << 20)
		| ((ap_uint<20>)item.eor << 19)
		| ((ap_uint<19>)item.col << 3)
		| item.destination;
}

static TapaBankedMergeItem tapa_merge_terminal() {
#pragma HLS INLINE
	TapaBankedMergeItem item;
	item.row = 0;
	item.col = 0;
	item.value = 0;
	item.products = 0;
	item.errors = 0;
	item.destination = 0;
	item.eor = false;
	item.heavy = false;
	item.broadcast = false;
	item.last = true;
	return item;
}

void tapa_merge_route_source(
		tapa::istream<TapaProductPacket>& input,
		tapa::ostream<TapaProductPacket>& bypass,
		tapa::ostream<TapaBankedMergeItem>& merge) {
#pragma HLS INLINE off
	bool done = false;
	while (!done) {
		const TapaProductPacket packet = input.read();
		if (packet[552]) {
			bypass.write(packet);
			done = true;
			break;
		}
		const ap_uint<2> mode = packet.range(549, 548);
		const bool merge_route = mode == ADAPT_FP32_MERGE
			|| mode == ADAPT_FP32_DIRECT;
		if (!merge_route) {
			bypass.write(packet);
			continue;
		}
		const id_t row = packet.range(547, 516);
		if (packet[551]) {
			TapaBankedMergeItem eor;
			eor.row = row;
			eor.col = 0;
			eor.value = 0;
			eor.products = packet.range(31, 0);
			eor.errors = packet[553] ? ap_uint<2>(1) : ap_uint<2>(0);
			eor.destination = row & 7;
			eor.eor = true;
			eor.heavy = false;
			// Route the boundary with the row's numerical data.  All eight shard
			// sources emit one boundary, so the owner root can close every input of
			// its reduction tree.  Broadcasting boundaries to unrelated roots ties
			// the eight finite-FIFO paths together and can form a wait cycle under
			// sustained traffic.
			eor.broadcast = false;
			eor.last = false;
			merge.write(eor);
			continue;
		}
		const ap_uint<4> valid = packet.range(515, 512);
		for (int lane = 0; lane < 8; ++lane) {
#pragma HLS PIPELINE II=1
			if (lane >= valid) continue;
			TapaBankedMergeItem item;
			item.row = row;
			item.col = packet.range(lane * 64 + 15, lane * 64);
			item.value = packet.range(lane * 64 + 63, lane * 64 + 32);
			item.products = 0;
			item.errors = valid == 0 || valid > 8
				? ap_uint<2>(1) : ap_uint<2>(0);
			// Keep every row within one root.  Different rows still occupy eight
			// roots concurrently, while no row can form a data/EOR wait cycle
			// across destination branches.
			item.destination = row & 7;
			item.eor = false;
			item.heavy = false;
			item.broadcast = false;
			item.last = false;
			merge.write(item);
		}
	}
	merge.write(tapa_merge_terminal());
}

// Split one destination bit.  A row and its boundary take the same branch;
// the retained broadcast case is protocol-compatible with older diagnostics.
template <int BIT>
static void tapa_merge_flexible_split_impl(
			tapa::istream<TapaBankedMergeItem>& input,
			tapa::ostream<TapaBankedMergeItem>& low,
			tapa::ostream<TapaBankedMergeItem>& high) {
#pragma HLS INLINE off
	TapaBankedMergeItem held_low;
	TapaBankedMergeItem held_high;
	bool held_valid = false;
	bool low_pending = false;
	bool high_pending = false;
	bool done = false;
	while (!done) {
	#pragma HLS PIPELINE II=1
	#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
		if (!held_valid) {
			TapaBankedMergeItem source;
			if (input.try_read(source)) {
				held_low = source;
				held_high = source;
				held_valid = true;
				if (source.last) {
					low_pending = true;
					high_pending = true;
				} else if (source.broadcast) {
					held_low.destination[BIT] = 0;
					held_high.destination[BIT] = 1;
					if (BIT == 2) {
						held_low.broadcast = false;
						held_high.broadcast = false;
					}
					low_pending = true;
					high_pending = true;
				} else {
					low_pending = !source.destination[BIT];
					high_pending = source.destination[BIT];
				}
			}
		}
		if (held_valid) {
			if (low_pending && low.try_write(held_low)) low_pending = false;
			if (high_pending && high.try_write(held_high)) high_pending = false;
			if (!low_pending && !high_pending) {
				done = held_low.last;
				held_valid = false;
			}
		}
	}
}

void tapa_merge_flexible_split0(
		tapa::istream<TapaBankedMergeItem>& input,
		tapa::ostream<TapaBankedMergeItem>& low,
		tapa::ostream<TapaBankedMergeItem>& high) {
	tapa_merge_flexible_split_impl<0>(input, low, high);
}

void tapa_merge_flexible_split1(
		tapa::istream<TapaBankedMergeItem>& input,
		tapa::ostream<TapaBankedMergeItem>& low,
		tapa::ostream<TapaBankedMergeItem>& high) {
	tapa_merge_flexible_split_impl<1>(input, low, high);
}

void tapa_merge_flexible_split2(
		tapa::istream<TapaBankedMergeItem>& input,
		tapa::ostream<TapaBankedMergeItem>& low,
		tapa::ostream<TapaBankedMergeItem>& high) {
	tapa_merge_flexible_split_impl<2>(input, low, high);
}

// One timing-safe eight-way root.  TAPA replicates this task eight times, one
// per row-context/hash bank.  Keeping each root as its own task avoids the
// Vitis HLS 2022.2 Block_entry scheduler crash triggered by a single wrapper
// containing all 56 binary nodes, while retaining eight concurrently active
// physical roots and a balanced FP32 reduction tree.
void tapa_merge_reduce8(
		tapa::istream<TapaBankedMergeItem>& input0,
		tapa::istream<TapaBankedMergeItem>& input1,
		tapa::istream<TapaBankedMergeItem>& input2,
		tapa::istream<TapaBankedMergeItem>& input3,
		tapa::istream<TapaBankedMergeItem>& input4,
		tapa::istream<TapaBankedMergeItem>& input5,
		tapa::istream<TapaBankedMergeItem>& input6,
		tapa::istream<TapaBankedMergeItem>& input7,
		tapa::ostream<TapaBankedMergeItem>& output) {
#pragma HLS INLINE off
	TapaBankedMergeItem head[8];
	bool valid[8];
	bool ended[8];
#pragma HLS ARRAY_PARTITION variable=head complete
#pragma HLS ARRAY_PARTITION variable=valid complete
#pragma HLS ARRAY_PARTITION variable=ended complete
	for (int source = 0; source < 8; ++source) {
#pragma HLS UNROLL
		valid[source] = false;
		ended[source] = false;
	}
	while (!(ended[0] && ended[1] && ended[2] && ended[3]
			&& ended[4] && ended[5] && ended[6] && ended[7])) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
#define TAPA_ROOT_REFILL(S, STREAM) \
		if (!valid[S] && !ended[S]) { \
			const TapaBankedMergeItem item = STREAM.read(); \
			if (item.last) ended[S] = true; \
			else { head[S] = item; valid[S] = true; } \
		}
		TAPA_ROOT_REFILL(0, input0)
		TAPA_ROOT_REFILL(1, input1)
		TAPA_ROOT_REFILL(2, input2)
		TAPA_ROOT_REFILL(3, input3)
		TAPA_ROOT_REFILL(4, input4)
		TAPA_ROOT_REFILL(5, input5)
		TAPA_ROOT_REFILL(6, input6)
		TAPA_ROOT_REFILL(7, input7)
#undef TAPA_ROOT_REFILL
		const bool ready = (valid[0] || ended[0])
			&& (valid[1] || ended[1]) && (valid[2] || ended[2])
			&& (valid[3] || ended[3]) && (valid[4] || ended[4])
			&& (valid[5] || ended[5]) && (valid[6] || ended[6])
			&& (valid[7] || ended[7]);
		const bool active = valid[0] || valid[1] || valid[2] || valid[3]
			|| valid[4] || valid[5] || valid[6] || valid[7];
		if (!ready || !active) continue;
		ap_uint<52> key[8];
#pragma HLS ARRAY_PARTITION variable=key complete
		for (int source = 0; source < 8; ++source) {
#pragma HLS UNROLL
			key[source] = valid[source]
				? tapa_merge_item_key(head[source]) : ~ap_uint<52>(0);
		}
		const ap_uint<52> min01 = key[0] < key[1] ? key[0] : key[1];
		const ap_uint<52> min23 = key[2] < key[3] ? key[2] : key[3];
		const ap_uint<52> min45 = key[4] < key[5] ? key[4] : key[5];
		const ap_uint<52> min67 = key[6] < key[7] ? key[6] : key[7];
		const ap_uint<52> min03 = min01 < min23 ? min01 : min23;
		const ap_uint<52> min47 = min45 < min67 ? min45 : min67;
		const ap_uint<52> minimum_key = min03 < min47 ? min03 : min47;
		TapaBankedMergeItem minimum = key[0] == minimum_key ? head[0]
			: key[1] == minimum_key ? head[1]
			: key[2] == minimum_key ? head[2]
			: key[3] == minimum_key ? head[3]
			: key[4] == minimum_key ? head[4]
			: key[5] == minimum_key ? head[5]
			: key[6] == minimum_key ? head[6] : head[7];
		bool consume[8];
		float contribution[8];
	id_t products[8];
	ap_uint<2> errors[8];
#pragma HLS ARRAY_PARTITION variable=consume complete
#pragma HLS ARRAY_PARTITION variable=contribution complete
#pragma HLS ARRAY_PARTITION variable=products complete
#pragma HLS ARRAY_PARTITION variable=errors complete
		for (int source = 0; source < 8; ++source) {
#pragma HLS UNROLL
			consume[source] = valid[source] && key[source] == minimum_key
				&& tapa_merge_same_key(head[source], minimum);
			contribution[source] = consume[source] && !head[source].eor
				? tapa_bits_to_float(head[source].value) : 0.0f;
			products[source] = consume[source] ? head[source].products : 0;
			errors[source] = consume[source]
				? head[source].errors : ap_uint<2>(0);
			if (consume[source]) valid[source] = false;
		}
		const float sum = tapa_sum8_fp32(contribution[0], contribution[1],
			contribution[2], contribution[3], contribution[4], contribution[5],
			contribution[6], contribution[7]);
		minimum.products = ((products[0] + products[1])
			+ (products[2] + products[3])) + ((products[4] + products[5])
			+ (products[6] + products[7]));
		minimum.errors = (errors[0] | errors[1] | errors[2] | errors[3])
			| (errors[4] | errors[5] | errors[6] | errors[7]);
		minimum.last = false;
		if (minimum.eor) {
			minimum.value = 0;
			output.write(minimum);
		} else if (tapa_nonzero(sum)) {
			minimum.value = tapa_float_to_bits(sum);
			output.write(minimum);
		}
	}
	output.write(tapa_merge_terminal());
}

void tapa_merge_reduce2(tapa::istream<TapaBankedMergeItem>& input0,
		tapa::istream<TapaBankedMergeItem>& input1,
		tapa::ostream<TapaBankedMergeItem>& output) {
#pragma HLS INLINE off
	TapaBankedMergeItem head[2];
	bool valid[2] = {false, false};
	bool ended[2] = {false, false};
#pragma HLS ARRAY_PARTITION variable=head complete
#pragma HLS ARRAY_PARTITION variable=valid complete
#pragma HLS ARRAY_PARTITION variable=ended complete
	while (!(ended[0] && ended[1])) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
		if (!valid[0] && !ended[0]) {
			TapaBankedMergeItem item;
			if (input0.try_read(item)) {
				if (item.last) ended[0] = true;
				else { head[0] = item; valid[0] = true; }
			}
		}
		if (!valid[1] && !ended[1]) {
			TapaBankedMergeItem item;
			if (input1.try_read(item)) {
				if (item.last) ended[1] = true;
				else { head[1] = item; valid[1] = true; }
			}
		}
		const bool ready = (valid[0] || ended[0]) && (valid[1] || ended[1]);
		if (!ready || (!valid[0] && !valid[1])) continue;
		const ap_uint<52> key0 = valid[0]
			? tapa_merge_item_key(head[0]) : ~ap_uint<52>(0);
		const ap_uint<52> key1 = valid[1]
			? tapa_merge_item_key(head[1]) : ~ap_uint<52>(0);
		const ap_uint<52> minimum_key = key0 < key1 ? key0 : key1;
		const TapaBankedMergeItem minimum
			= key0 == minimum_key ? head[0] : head[1];
		const bool consume0 = valid[0] && key0 == minimum_key
			&& tapa_merge_same_key(head[0], minimum);
		const bool consume1 = valid[1] && key1 == minimum_key
			&& tapa_merge_same_key(head[1], minimum);
		const float value0 = consume0 && !head[0].eor
			? tapa_bits_to_float(head[0].value) : 0.0f;
		const float value1 = consume1 && !head[1].eor
			? tapa_bits_to_float(head[1].value) : 0.0f;
		const float sum = value0 + value1;
#pragma HLS BIND_OP variable=sum op=fadd impl=fulldsp latency=5
		if (consume0) valid[0] = false;
		if (consume1) valid[1] = false;
		TapaBankedMergeItem result = minimum;
		result.products = (consume0 ? head[0].products : (id_t)0)
			+ (consume1 ? head[1].products : (id_t)0);
		result.errors = (consume0 ? head[0].errors : ap_uint<2>(0))
			| (consume1 ? head[1].errors : ap_uint<2>(0));
		result.last = false;
		if (minimum.eor) {
			result.value = 0;
			output.write(result);
		} else if (tapa_nonzero(sum)) {
			result.value = tapa_float_to_bits(sum);
			output.write(result);
		}
	}
	output.write(tapa_merge_terminal());
}

// Retain the padding filter as a compatibility stage.  Owner-routed boundaries
// no longer create padding at non-owner roots.
template <int ROOT>
static void tapa_merge_flexible_filter_padding_impl(
		tapa::istream<TapaBankedMergeItem>& input,
		tapa::ostream<TapaBankedMergeItem>& output) {
#pragma HLS INLINE off
	bool done = false;
	while (!done) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
		const TapaBankedMergeItem item = input.read();
		if (item.last) {
			output.write(item);
			done = true;
		} else if (!(item.heavy && item.eor
				&& (ap_uint<3>)ROOT == (ap_uint<3>)(item.row & 7))) {
			TapaBankedMergeItem forwarded = item;
			// `heavy` marks only the pre-data padding inside this fabric.  Clear
			// it before the common ordered output stage.
			forwarded.heavy = false;
			output.write(forwarded);
		}
	}
}

#define TAPA_DEFINE_MERGE_PADDING_FILTER(ROOT) \
	void tapa_merge_flexible_filter_padding##ROOT( \
			tapa::istream<TapaBankedMergeItem>& input, \
			tapa::ostream<TapaBankedMergeItem>& output) { \
		tapa_merge_flexible_filter_padding_impl<ROOT>(input, output); \
	}
TAPA_DEFINE_MERGE_PADDING_FILTER(0)
TAPA_DEFINE_MERGE_PADDING_FILTER(1)
TAPA_DEFINE_MERGE_PADDING_FILTER(2)
TAPA_DEFINE_MERGE_PADDING_FILTER(3)
TAPA_DEFINE_MERGE_PADDING_FILTER(4)
TAPA_DEFINE_MERGE_PADDING_FILTER(5)
TAPA_DEFINE_MERGE_PADDING_FILTER(6)
TAPA_DEFINE_MERGE_PADDING_FILTER(7)
#undef TAPA_DEFINE_MERGE_PADDING_FILTER

static ap_uint<512> tapa_merge_insert64(ap_uint<512> packet,
		ap_uint<3> position, ap_uint<64> item) {
#pragma HLS INLINE
	switch ((unsigned)position) {
	case 0: packet.range(63, 0) = item; break;
	case 1: packet.range(127, 64) = item; break;
	case 2: packet.range(191, 128) = item; break;
	case 3: packet.range(255, 192) = item; break;
	case 4: packet.range(319, 256) = item; break;
	case 5: packet.range(383, 320) = item; break;
	case 6: packet.range(447, 384) = item; break;
	default: packet.range(511, 448) = item; break;
	}
	return packet;
}

using TapaMergeRowControl = ap_uint<33>;

// Duplicate row metadata once, before the numerical routes diverge.  The
// selector receives only MERGE/DIRECT row IDs and uses it as the authoritative
// output order; the eight EOR watermarks prove that every root crossed the row.
void tapa_merge_control_fork(
		tapa::istream<TapaRowHeader>& input,
		tapa::ostream<TapaRowHeader>& forwarded,
		tapa::ostream<TapaMergeRowControl>& merge_rows) {
#pragma HLS INLINE off
	bool done = false;
	while (!done) {
#pragma HLS PIPELINE II=1
		const TapaRowHeader header = input.read();
		forwarded.write(header);
		TapaMergeRowControl control = 0;
		if (header[66]) {
			control[32] = 1;
			merge_rows.write(control);
			done = true;
		} else {
			const ap_uint<2> mode = header.range(65, 64);
			if (mode == ADAPT_FP32_MERGE || mode == ADAPT_FP32_DIRECT) {
				control.range(31, 0) = header.range(31, 0);
				merge_rows.write(control);
			}
		}
	}
}

void tapa_merge_ordered_select(
		tapa::istream<TapaMergeRowControl>& merge_rows,
		tapa::istream<TapaBankedMergeItem>& input0,
		tapa::istream<TapaBankedMergeItem>& input1,
		tapa::istream<TapaBankedMergeItem>& input2,
		tapa::istream<TapaBankedMergeItem>& input3,
		tapa::istream<TapaBankedMergeItem>& input4,
		tapa::istream<TapaBankedMergeItem>& input5,
		tapa::istream<TapaBankedMergeItem>& input6,
		tapa::istream<TapaBankedMergeItem>& input7,
		tapa::ostream<TapaMergeSparsePacket>& output) {
#pragma HLS INLINE off
	TapaBankedMergeItem head[8];
	bool valid[8];
	bool ended[8];
#pragma HLS ARRAY_PARTITION variable=head complete
#pragma HLS ARRAY_PARTITION variable=valid complete
#pragma HLS ARRAY_PARTITION variable=ended complete
	for (int root = 0; root < 8; ++root) {
#pragma HLS UNROLL
		valid[root] = false;
		ended[root] = false;
	}
	TapaMergeRowControl control = 0;
	bool control_valid = false;
	bool control_terminal = false;
	ap_uint<8> eor_mask = 0;
	id_t eor_products = 0;
	ap_uint<2> eor_errors = 0;
	bool eor_products_valid = false;
	bool done = false;
	while (!done) {
	#pragma HLS PIPELINE II=1
	#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
#define TAPA_SELECTOR_REFILL(ROOT, STREAM) \
		if (!valid[ROOT] && !ended[ROOT]) { \
			TapaBankedMergeItem next; \
			if (STREAM.try_read(next)) { \
				if (next.last) ended[ROOT] = true; \
				else { head[ROOT] = next; valid[ROOT] = true; } \
			} \
		}
		TAPA_SELECTOR_REFILL(0, input0)
		TAPA_SELECTOR_REFILL(1, input1)
		TAPA_SELECTOR_REFILL(2, input2)
		TAPA_SELECTOR_REFILL(3, input3)
		TAPA_SELECTOR_REFILL(4, input4)
		TAPA_SELECTOR_REFILL(5, input5)
		TAPA_SELECTOR_REFILL(6, input6)
		TAPA_SELECTOR_REFILL(7, input7)
#undef TAPA_SELECTOR_REFILL

		if (!control_valid && !control_terminal) {
			TapaMergeRowControl next_control;
			if (merge_rows.try_read(next_control)) {
				if (next_control[32]) control_terminal = true;
				else { control = next_control; control_valid = true; }
			}
		}
		const bool all_ended = ended[0] && ended[1] && ended[2] && ended[3]
			&& ended[4] && ended[5] && ended[6] && ended[7];
		if (control_terminal && !control_valid) {
			if (all_ended) {
				TapaMergeSparsePacket terminal;
				terminal.row = 0;
				terminal.items = 0;
				terminal.mask = 0;
				terminal.products = 0;
				terminal.errors = 0;
				terminal.eor = false;
				terminal.heavy = false;
				terminal.last = true;
				output.write(terminal);
				done = true;
			} else {
				// Owner-only row completion can leave non-owner EOR watermarks in
				// front of the terminal tokens.  Drain them so every root can reach
				// its terminal marker after the final row control is consumed.
				for (int root = 0; root < 8; ++root) {
				#pragma HLS UNROLL
					if (valid[root]) valid[root] = false;
				}
			}
			continue;
		}
		if (!control_valid) continue;
		const id_t expected_row = control.range(31, 0);
		const ap_uint<3> owner = expected_row & 7;

		ap_uint<8> next_eor_mask = eor_mask;
		id_t next_eor_products = eor_products;
		ap_uint<2> next_eor_errors = eor_errors;
		bool next_eor_products_valid = eor_products_valid;
		for (int root = 0; root < 8; ++root) {
	#pragma HLS UNROLL
			// A pipelined row transition can retain an EOR that contributed to
			// the previous iteration's complete mask.  Retire that monotonic
			// watermark here so it cannot hide the next row on this root.
			if (valid[root] && head[root].row < expected_row) {
				if (!head[root].eor) next_eor_errors |= ap_uint<2>(2);
				valid[root] = false;
			} else if (valid[root] && head[root].row == expected_row
					&& head[root].eor && !next_eor_mask[root]) {
				if (!next_eor_products_valid) {
					next_eor_products = head[root].products;
					next_eor_products_valid = true;
				} else if (next_eor_products != head[root].products) {
					next_eor_errors |= ap_uint<2>(2);
				}
				next_eor_errors |= head[root].errors;
				next_eor_mask[root] = 1;
				valid[root] = false;
			}
		}
		eor_mask = next_eor_mask;
		eor_products = next_eor_products;
		eor_errors = next_eor_errors;
		eor_products_valid = next_eor_products_valid;

		if (valid[(unsigned)owner]
				&& head[(unsigned)owner].row == expected_row
				&& !head[(unsigned)owner].eor) {
			const TapaBankedMergeItem item = head[(unsigned)owner];
			valid[(unsigned)owner] = false;
			TapaMergeSparsePacket packet;
			packet.row = expected_row;
			packet.items = 0;
			packet.mask = 0;
			packet.products = item.products;
			packet.errors = item.errors;
			packet.eor = false;
			packet.heavy = false;
			packet.last = false;
			ap_uint<64> packed = 0;
			packed.range(31, 0) = item.col;
			packed.range(63, 32) = item.value;
			const ap_uint<3> lane = item.col & 7;
			packet.items = tapa_merge_insert64(packet.items, lane, packed);
			packet.mask[lane] = 1;
			output.write(packet);
			// Numerical tokens and all eight source boundaries for a row are routed
			// exclusively to owner=row&7.  The owner's reduced EOR is ordered after
			// all numerical data for this row and closes it without cross-root waits.
		} else if (next_eor_mask[(unsigned)owner]) {
			TapaMergeSparsePacket packet;
			packet.row = expected_row;
			packet.items = 0;
			packet.mask = 0;
			packet.products = next_eor_products;
			packet.errors = next_eor_errors;
			packet.eor = true;
			packet.heavy = false;
			packet.last = false;
			output.write(packet);
			control_valid = false;
			eor_mask = 0;
			eor_products = 0;
			eor_errors = 0;
			eor_products_valid = false;
		}
	}
}

void tapa_merge_ordered_compact(tapa::istream<TapaMergeSparsePacket>& input,
		tapa::ostream<TapaMergeCompactPacket>& output) {
#pragma HLS INLINE off
	bool done = false;
	while (!done) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
		const TapaMergeSparsePacket source = input.read();
		TapaMergeCompactPacket result;
		result.row = source.row;
		result.items = 0;
		result.count = 0;
		result.products = source.products;
		result.errors = source.errors;
		result.eor = source.eor;
		result.heavy = source.heavy;
		result.last = source.last;
		for (int lane = 0; lane < 8; ++lane) {
#pragma HLS UNROLL
			if (source.mask[lane]) {
				const ap_uint<64> item
					= source.items.range(lane * 64 + 63, lane * 64);
				result.items = tapa_merge_insert64(
					result.items, result.count, item);
				result.count++;
			}
		}
		output.write(result);
		done = source.last;
	}
}

void tapa_merge_ordered_emit(tapa::istream<TapaMergeCompactPacket>& input,
		tapa::ostream<TapaMergeResultPacket>& output) {
#pragma HLS INLINE off
	bool done = false;
	while (!done) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=1 max=1048576 avg=4096
		const TapaMergeCompactPacket source = input.read();
		TapaMergeResultPacket packet = 0;
		packet.range(511, 0) = source.items;
		packet.range(515, 512) = source.count;
		packet.range(547, 516) = source.row;
		packet[548] = source.eor;
		packet[549] = source.last;
		packet.range(551, 550) = source.errors;
		packet[552] = source.heavy;
		packet.range(584, 553) = source.products;
		output.write(packet);
		done = source.last;
	}
}
