export module rstd.parse.index;
export import rstd.parse.cursor;
import rstd.alloc;

using namespace rstd::prelude;
using ::alloc::vec::Vec;

export namespace rstd::parse
{

enum class LineBreaks
{
    Lf,
    Universal
};

/// Offsets are in input units. Rows are zero-based, diagnostic lines and columns one-based.
template<typename Unit, typename Offset = usize, LineBreaks Breaks = LineBreaks::Universal>
    requires((mtp::same_as<Unit, u8> || mtp::same_as<Unit, u16>) &&
             (mtp::same_as<Offset, usize> || mtp::same_as<Offset, u32>))
class LineIndex {
    // The first line always starts at zero.
    Vec<Offset> starts_;
    usize       length_ {};

    void check_source(slice<Unit> source) const noexcept {
        if (source.len() != length_) rstd::panic("parse line index source length mismatch");
    }

    static auto inside_crlf(slice<Unit> source, usize offset) noexcept -> bool {
        return Breaks == LineBreaks::Universal && offset > usize() && offset < source.len() &&
               source[offset - usize(1)] == Unit('\r') && source[offset] == Unit('\n');
    }

public:
    LineIndex() = default;
    explicit LineIndex(slice<Unit> source) { update(source); }

    void update(slice<Unit> source) {
        update(source, [](Unit) {
            return false;
        });
    }

    template<typename ExtraBreak>
        requires PredicateFor<ExtraBreak, Unit>
    void update(slice<Unit> source, const ExtraBreak& extra) {
        if (source.len().to_primitive() > Offset::MAX.to_primitive())
            rstd::panic("parse line index offset overflow");
        starts_.clear();
        length_ = source.len();
        for (usize i {}; i < length_; ++i) {
            auto value = source[i];
            if (Breaks == LineBreaks::Universal && value == Unit('\r')) {
                if (i + usize(1) < length_ && source[i + usize(1)] == Unit('\n')) ++i;
            } else if (value != Unit('\n') && ! extra(value)) {
                continue;
            }
            starts_.push(rstd::as_cast<Offset>(i + usize(1)));
        }
    }

    auto len() const noexcept -> usize { return length_; }
    auto line_count() const noexcept -> usize { return starts_.len() + usize(1); }
    auto used_bytes() const noexcept -> usize { return starts_.len() * usize(sizeof(Offset)); }
    auto retained_bytes() const noexcept -> usize {
        return starts_.capacity() * usize(sizeof(Offset));
    }

    auto line_start(usize line) const noexcept -> usize {
        if (line >= line_count()) rstd::panic("parse line number is out of bounds");
        return line == usize() ? usize() : rstd::as_cast<usize>(starts_[line - usize(1)]);
    }

    auto line_at(usize offset) const noexcept -> usize {
        if (offset > length_) rstd::panic("parse source offset is out of bounds");
        usize lower {};
        auto  upper = starts_.len();
        while (lower < upper) {
            auto middle = lower + (upper - lower) / usize(2);
            if (rstd::as_cast<usize>(starts_[middle]) <= offset)
                lower = middle + usize(1);
            else
                upper = middle;
        }
        return lower;
    }

    auto position(usize offset) const noexcept -> SourcePosition {
        auto line = line_at(offset);
        return { line + usize(1), offset - line_start(line) + usize(1) };
    }

    /// Like a cursor that has already consumed the CR of a CRLF pair.
    auto prefix_position(slice<Unit> source, usize offset) const noexcept -> SourcePosition {
        check_source(source);
        return position(inside_crlf(source, offset) ? offset + usize(1) : offset);
    }

    /// Pass the source used by update. The line terminator is excluded.
    auto content_span(slice<Unit> source, usize line) const noexcept -> UnitSpan<Unit> {
        check_source(source);
        auto begin = line_start(line);
        if (line == starts_.len()) return { begin, length_ };
        auto end = line_start(line + usize(1)) - usize(1);
        if (inside_crlf(source, end)) --end;
        return { begin, end };
    }
};

} // namespace rstd::parse
