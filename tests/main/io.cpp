#include <cerrno>
#include <rstd/test/gtest.hpp>
#include <rstd/macro.hpp>
import rstd;
import rstd.core;
#if RSTD_OS_WINDOWS
extern "C" __declspec(dllimport) void __stdcall SetLastError(unsigned long error);
#endif

using namespace rstd;
using namespace rstd::io;
using namespace rstd::literals;
using rstd::io::error::Error;
using rstd::io::error::ErrorKind;
using rstd::vec::Vec;

auto native_bytes(slice<u8> value) -> Vec<u8> {
    return Vec<u8>::from(value);
}

template<rstd::size_t N>
auto logical_bytes(const byte (&values)[N]) -> slice<u8> {
    [[unsafe]] { return slice<u8>::from_raw_parts(values, usize(N)); }
}

template<rstd::size_t N>
auto logical_bytes(byte (&values)[N]) -> mut_ref<u8[]> {
    [[unsafe]] { return mut_ref<u8[]>::from_raw_parts(values, usize(N)); }
}

// ── ErrorKind ─────────────────────────────────────────────────────────────

TEST(Io, ErrorKindDisplay) {
    auto e = ErrorKind { ErrorKind::NotFound };
    auto s = rstd::format("{}", e);
    EXPECT_EQ(s, "entity not found"_str);
}

TEST(Io, ErrorKindDebug) {
    auto e = ErrorKind { ErrorKind::PermissionDenied };
    auto s = rstd::format("{:?}", e);
    EXPECT_EQ(s, "permission denied"_str);
}

// ── Error ─────────────────────────────────────────────────────────────────

TEST(Io, ErrorFromKind) {
    auto e = Error::from_kind(ErrorKind { ErrorKind::NotFound });
    EXPECT_EQ(e.tag(), Error::Tag::Kind);
    EXPECT_EQ(e.kind(), ErrorKind { ErrorKind::NotFound });
    EXPECT_TRUE(e.raw_os_error().is_none());
}

TEST(Io, ErrorFromOsError) {
    auto e = Error::from_raw_os_error(i32(2)); // ENOENT on Linux
    EXPECT_EQ(e.tag(), Error::Tag::Os);
    EXPECT_EQ(e.kind(), ErrorKind { ErrorKind::NotFound });
    EXPECT_EQ(e.raw_os_error().unwrap_unchecked(), i32(2));
}

TEST(Io, LastOsError) {
#if RSTD_OS_WINDOWS
    SetLastError(2);
#else
    [[unsafe]] { errno = ENOENT; }
#endif
    auto e = Error::last_os_error();
#if RSTD_OS_WINDOWS
    EXPECT_EQ(e.raw_os_error().unwrap_unchecked(), i32(2));
#else
    EXPECT_EQ(e.raw_os_error().unwrap_unchecked(), i32(ENOENT));
#endif
    EXPECT_EQ(e.kind(), ErrorKind { ErrorKind::NotFound });
}

TEST(Io, ErrorDisplay) {
    auto e = Error::from_kind(ErrorKind { ErrorKind::TimedOut });
    EXPECT_EQ(rstd::format("{}", e), "timed out"_str);
}

TEST(Io, ErrorOsDisplay) {
    auto e = Error::from_raw_os_error(i32(2));
    auto s = rstd::format("{}", e);
    EXPECT_EQ(s, "entity not found (os error 2)"_str);
}

TEST(Io, ErrorMessage) {
    auto e = Error::from_static_message(io::error::Error_READ_EXACT_EOF);
    EXPECT_EQ(e.tag(), Error::Tag::Message);
    EXPECT_EQ(e.kind(), ErrorKind { ErrorKind::UnexpectedEof });
    EXPECT_EQ(rstd::format("{}", e), "failed to fill whole buffer"_str);
}

TEST(Io, ErrorDebug) {
    auto e = Error::from_raw_os_error(i32(13)); // EACCES
    auto s = rstd::format("{:?}", e);
    EXPECT_EQ(s, "Os(13)"_str);
}

// ── SeekFrom ──────────────────────────────────────────────────────────────

TEST(Io, SeekFrom) {
    auto s = SeekFrom::from_start(u64(42));
    EXPECT_EQ(s.which, SeekFrom::Which::Start);
    EXPECT_EQ(s.start, u64(42));
    EXPECT_EQ(s.offset, i64());

    auto e = SeekFrom::from_end(i64(-10));
    EXPECT_EQ(e.which, SeekFrom::Which::End);
    EXPECT_EQ(e.offset, i64(-10));

    auto c = SeekFrom::from_current(i64());
    EXPECT_EQ(c.which, SeekFrom::Which::Current);
}

// ── write_all via in-memory Write impl ────────────────────────────────────

struct BufWrite {
    byte  data[256] {};
    usize pos {};
};

template<>
struct rstd::Impl<io::Write, BufWrite> : ImplBase<BufWrite> {
    auto write(slice<u8> buf) -> io::Result<usize> {
        auto& self = this->self();
        usize n    = rstd::min(buf.len(), usize(sizeof(self.data)) - self.pos);
        [[unsafe]] {
            auto destination =
                mut_ref<u8[]>::from_raw_parts(self.data + self.pos.to_primitive(), n);
            rstd::mem::memcpy(destination.as_raw_ptr(), buf.as_raw_ptr(), n);
            self.pos += n;
            return Ok(n);
        }
    }
    auto flush() -> io::Result<empty> { return Ok(empty {}); }
};

TEST(Io, WriteAll) {
    BufWrite w;
    auto     msg = native_bytes("hello world"_bytes);
    auto     res = io::write_all(w, msg.as_slice());
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(w.pos, usize(11));
    EXPECT_EQ(u8::from_byte(w.data[0]), u8('h'));
    EXPECT_EQ(u8::from_byte(w.data[10]), u8('d'));
}

// ── read_exact via in-memory Read impl ────────────────────────────────────

struct MemRead {
    const byte* data;
    usize       len;
    usize       pos {};
};

struct MemReadAt {
    const byte* data;
    usize       len;

    auto read_buf_at(io::BorrowedCursor buf, u64 offset) const -> io::Result<empty> {
        auto position = try_from<usize>(offset);
        if (position.is_err() || *position >= len) return Ok(empty {});
        auto count = rstd::min(buf.capacity(), len - *position);
        [[unsafe]] {
            buf.append(slice<u8>::from_raw_parts(data + position->to_primitive(), count));
        }
        return Ok(empty {});
    }
};

struct ShortRead {
    slice<u8> bytes;
    usize     position {};
};

template<>
struct rstd::Impl<io::Read, ShortRead> : rstd::ImplBase<ShortRead> {
    auto read_buf(io::BorrowedCursor buf) -> io::Result<empty> {
        auto& self = this->self();
        if (buf.capacity() == usize() || self.position == self.bytes.len()) return Ok(empty {});
        buf.append(self.bytes.subslice(self.position, usize(1)));
        self.position += usize(1);
        if (self.position == usize(1)) return Err(Error::from_kind({ ErrorKind::Interrupted }));
        if (self.position == usize(2)) return Err(Error::from_kind({ ErrorKind::TimedOut }));
        return Ok(empty {});
    }
};

template<>
struct rstd::Impl<io::ReadAt, MemReadAt> : rstd::ImplBase<MemReadAt> {
    auto read_buf_at(io::BorrowedCursor buf, u64 offset) const -> io::Result<empty> {
        return this->self().read_buf_at(rstd::move(buf), offset);
    }
};

template<>
struct rstd::Impl<io::Read, MemRead> : rstd::ImplBase<MemRead> {
    auto read_buf(io::BorrowedCursor buf) -> io::Result<empty> {
        auto& self = this->self();
        usize n    = rstd::min(buf.capacity(), self.len - self.pos);
        [[unsafe]] {
            buf.append(slice<u8>::from_raw_parts(self.data + self.pos.to_primitive(), n));
        }
        self.pos += n;
        return Ok(empty {});
    }
};

TEST(Io, ReadExact) {
    auto    src = native_bytes("abcdef"_bytes);
    MemRead r { src.data(), src.len(), usize() };
    byte    dst[4] {};
    auto    res = io::read_exact(r, logical_bytes(dst));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(u8::from_byte(dst[0]), u8('a'));
    EXPECT_EQ(u8::from_byte(dst[3]), u8('d'));
    EXPECT_EQ(r.pos, usize(4));
}

TEST(Io, ReadExactUnexpectedEof) {
    auto    src = native_bytes("ab"_bytes);
    MemRead r { src.data(), src.len(), usize() };
    byte    dst[4] {};
    auto    res = io::read_exact(r, logical_bytes(dst));
    EXPECT_TRUE(res.is_err());
    EXPECT_EQ(res.unwrap_err_unchecked().kind(), ErrorKind { ErrorKind::UnexpectedEof });
}

TEST(Io, ReadExactAtDoesNotChangeSourceState) {
    auto      src = native_bytes("abcdefgh"_bytes);
    MemReadAt source { src.data(), src.len() };
    byte      dst[4] {};

    auto result = io::read_exact_at(source, logical_bytes(dst), u64(2));

    EXPECT_TRUE(result.is_ok());
    EXPECT_FALSE(rstd::mem::memcmp(dst, "cdef"_bytes.as_raw_ptr(), usize(4)));
}

TEST(Io, RangeReaderOwnsAnIndependentCursor) {
    auto src    = native_bytes("0123456789"_bytes);
    auto source = io::SharedReadAt::make(MemReadAt { src.data(), src.len() });
    auto first  = io::RangeReader::make(source.clone(), u64(2), u64(5)).unwrap_unchecked();
    auto second = io::RangeReader::make(rstd::move(source), u64(4), u64(3)).unwrap_unchecked();

    byte first_buf[3] {};
    byte second_buf[3] {};
    EXPECT_EQ(as<io::Read>(first).read(logical_bytes(first_buf)).unwrap_unchecked(), usize(3));
    EXPECT_EQ(as<io::Read>(second).read(logical_bytes(second_buf)).unwrap_unchecked(), usize(3));
    EXPECT_FALSE(rstd::mem::memcmp(first_buf, "234"_bytes.as_raw_ptr(), usize(3)));
    EXPECT_FALSE(rstd::mem::memcmp(second_buf, "456"_bytes.as_raw_ptr(), usize(3)));
    EXPECT_EQ(first.position(), u64(3));
    EXPECT_EQ(second.position(), u64(3));

    EXPECT_EQ(as<io::Seek>(first).seek(SeekFrom::from_end(i64(-2))).unwrap_unchecked(), u64(3));
    byte tail[2] {};
    EXPECT_EQ(as<io::Read>(first).read(logical_bytes(tail)).unwrap_unchecked(), usize(2));
    EXPECT_FALSE(rstd::mem::memcmp(tail, "56"_bytes.as_raw_ptr(), usize(2)));
}

TEST(Io, ReadRangeCreatesReusableReadersAndSubranges) {
    auto src    = native_bytes("0123456789"_bytes);
    auto source = io::SharedReadAt::make(MemReadAt { src.data(), src.len() });
    auto range  = io::ReadRange::make(rstd::move(source), u64(2), u64(6)).unwrap_unchecked();
    auto first  = range.reader();
    auto second = range.reader();
    auto tail   = range.subrange(u64(3), u64(2)).unwrap_unchecked().into_reader();

    byte first_buf[2] {};
    byte second_buf[2] {};
    byte tail_buf[2] {};
    EXPECT_EQ(as<io::Read>(first).read(logical_bytes(first_buf)).unwrap_unchecked(), usize(2));
    EXPECT_EQ(as<io::Read>(second).read(logical_bytes(second_buf)).unwrap_unchecked(), usize(2));
    EXPECT_EQ(as<io::Read>(tail).read(logical_bytes(tail_buf)).unwrap_unchecked(), usize(2));
    EXPECT_FALSE(rstd::mem::memcmp(first_buf, "23"_bytes.as_raw_ptr(), usize(2)));
    EXPECT_FALSE(rstd::mem::memcmp(second_buf, "23"_bytes.as_raw_ptr(), usize(2)));
    EXPECT_FALSE(rstd::mem::memcmp(tail_buf, "56"_bytes.as_raw_ptr(), usize(2)));
    EXPECT_TRUE(range.subrange(u64(5), u64(2)).is_err());
}

TEST(Io, ReadSeekHandleDispatchesBothCapabilities) {
    auto src    = native_bytes("abcdef"_bytes);
    auto source = io::SharedReadAt::make(MemReadAt { src.data(), src.len() });
    auto range  = io::RangeReader::make(rstd::move(source), u64(1), u64(4)).unwrap_unchecked();
    auto handle = io::ReadSeekHandle::make(rstd::move(range));

    byte out[2] {};
    EXPECT_EQ(handle->read(logical_bytes(out)).unwrap_unchecked(), usize(2));
    EXPECT_FALSE(rstd::mem::memcmp(out, "bc"_bytes.as_raw_ptr(), usize(2)));
    EXPECT_EQ(handle->seek(SeekFrom::from_start(u64())).unwrap_unchecked(), u64());
}

TEST(Io, BufReaderSeekUsesLogicalPosition) {
    auto source = native_bytes("0123456789"_bytes);
    auto reader = io::BufReader(io::Cursor<Vec<u8>>(rstd::move(source)), usize(4));

    byte prefix[2] {};
    EXPECT_EQ(as<io::Read>(reader).read(logical_bytes(prefix)).unwrap_unchecked(), usize(2));
    EXPECT_FALSE(rstd::mem::memcmp(prefix, "01"_bytes.as_raw_ptr(), usize(2)));

    EXPECT_EQ(as<io::Seek>(reader).seek(SeekFrom::from_current(i64(1))).unwrap_unchecked(), u64(3));
    byte current[1] {};
    EXPECT_EQ(as<io::Read>(reader).read(logical_bytes(current)).unwrap_unchecked(), usize(1));
    EXPECT_EQ(current[0], byte { '3' });

    EXPECT_EQ(as<io::Seek>(reader).seek(SeekFrom::from_start(u64(1))).unwrap_unchecked(), u64(1));
    EXPECT_EQ(as<io::Read>(reader).read(logical_bytes(current)).unwrap_unchecked(), usize(1));
    EXPECT_EQ(current[0], byte { '1' });

    EXPECT_EQ(as<io::Seek>(reader).seek(SeekFrom::from_end(i64(-1))).unwrap_unchecked(), u64(9));
    EXPECT_EQ(as<io::Read>(reader).read(logical_bytes(current)).unwrap_unchecked(), usize(1));
    EXPECT_EQ(current[0], byte { '9' });
}

TEST(Io, BufferedRangeHandlePreservesRandomAccessReads) {
    auto source_bytes = native_bytes("0123456789abcdefghijklmnopqrstuv"_bytes);
    auto source   = io::SharedReadAt::make(MemReadAt { source_bytes.data(), source_bytes.len() });
    auto range    = io::ReadRange::make(rstd::move(source), u64(2), u64(24)).unwrap_unchecked();
    auto buffered = io::BufReader(rstd::move(range).into_reader(), usize(8));
    auto reader   = io::ReadSeekHandle::make(rstd::move(buffered));

    for (rstd::size_t index = 0; index < 24; ++index) {
        if (index % 3 == 0) {
            auto const peek = (index + 5) % 24;
            EXPECT_EQ(reader->seek(SeekFrom::from_start(u64(peek))).unwrap_unchecked(), u64(peek));
            byte value[1] {};
            EXPECT_EQ(reader->read(logical_bytes(value)).unwrap_unchecked(), usize(1));
            EXPECT_EQ(u8::from_byte(value[0]).to_primitive(),
                      source_bytes[usize(peek + 2)].get().to_primitive());
            EXPECT_EQ(reader->seek(SeekFrom::from_start(u64(index))).unwrap_unchecked(),
                      u64(index));
        }

        byte value[1] {};
        EXPECT_EQ(reader->read(logical_bytes(value)).unwrap_unchecked(), usize(1));
        EXPECT_EQ(u8::from_byte(value[0]).to_primitive(),
                  source_bytes[usize(index + 2)].get().to_primitive());
    }
}

// ── Stdio smoke tests ─────────────────────────────────────────────────────

TEST(Io, EprintSmoke) {
    // Must compile and not crash.
    const char message[] { '[', 'i', 'o', ' ', 't', 'e', 's', 't', ']', '\n' };
    io::eprint_fmt({ message, 10, nullptr, 0 });
}

TEST(Io, PrintlnSmoke) {
    io::println<> {};
    io::println { "io println: {}", 42 };
}

// ── Cursor<Vec<u8>> ───────────────────────────────────────────────────────

TEST(Io, CursorVecRead) {
    Vec<u8> v = Vec<u8>::with_capacity(usize(5));
    for (u8 value : { u8(1), u8(2), u8(3), u8(4), u8(5) }) v.push(rstd::move(value));
    auto cur = io::Cursor<Vec<u8>>(rstd::move(v));
    byte buf[3] {};
    auto res = as<io::Read>(cur).read(logical_bytes(buf));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(3));
    EXPECT_EQ(u8::from_byte(buf[0]), u8(1));
    EXPECT_EQ(u8::from_byte(buf[2]), u8(3));
    EXPECT_EQ(cur.position(), u64(3));
}

TEST(Io, CursorVecWrite) {
    auto cur = io::Cursor<Vec<u8>>(Vec<u8>::with_capacity(usize()));
    auto res = as<io::Write>(cur).write("hi"_bytes);
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(2));
    EXPECT_EQ(cur.position(), u64(2));
    EXPECT_EQ(cur.get_ref().len(), usize(2));
    EXPECT_EQ(cur.get_ref()[usize()], u8('h'));
}

TEST(Io, CursorAcceptsExternalRawBuffers) {
    Vec<u8> source = Vec<u8>::make();
    source.push(u8(0));
    source.push(u8(128));
    source.push(u8(255));
    auto reader = io::Cursor<Vec<u8>>(rstd::move(source));

    byte destination[3] {};
    [[unsafe]] {
        auto writable = mut_ref<u8[]>::from_raw_parts(destination, usize(3));
        EXPECT_EQ(as<io::Read>(reader).read(writable).unwrap_unchecked(), usize(3));
        EXPECT_EQ(destination[0], byte {});
        EXPECT_EQ(destination[1], byte { 128 });
        EXPECT_EQ(destination[2], byte { 255 });

        const byte input[] { byte { 0x61 }, byte {}, byte { 0xff } };
        auto       writer   = io::Cursor<Vec<u8>>(Vec<u8>::make());
        auto       readable = slice<u8>::from_raw_parts(input, usize(3));
        EXPECT_EQ(as<io::Write>(writer).write(readable).unwrap_unchecked(), usize(3));
        EXPECT_EQ(writer.get_ref()[usize()], u8('a'));
        EXPECT_EQ(writer.get_ref()[usize(1)], u8());
        EXPECT_EQ(writer.get_ref()[usize(2)], u8(255));
    }
}

TEST(Io, CursorVecSeek) {
    Vec<u8> v = Vec<u8>::with_capacity(usize(4));
    for (u8 b : { u8(10), u8(20), u8(30), u8(40) }) v.push(rstd::move(b));
    auto cur = io::Cursor<Vec<u8>>(rstd::move(v));
    // Seek to end
    auto res = as<io::Seek>(cur).seek(io::SeekFrom::from_end(i64()));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), u64(4));
    // Seek back 2
    auto res2 = as<io::Seek>(cur).seek(io::SeekFrom::from_current(i64(-2)));
    EXPECT_TRUE(res2.is_ok());
    EXPECT_EQ(res2.unwrap_unchecked(), u64(2));
    byte buf[1] {};
    as<io::Read>(cur).read(logical_bytes(buf));
    EXPECT_EQ(u8::from_byte(buf[0]), u8(30));
}

TEST(Io, CursorVecBufRead) {
    Vec<u8> v = Vec<u8>::with_capacity(usize(3));
    for (u8 b : { u8(7), u8(8), u8(9) }) v.push(rstd::move(b));
    auto cur = io::Cursor<Vec<u8>>(rstd::move(v));
    auto res = as<io::BufRead>(cur).fill_buf();
    EXPECT_TRUE(res.is_ok());
    auto sl = res.unwrap_unchecked();
    EXPECT_EQ(sl.len(), usize(3));
    EXPECT_EQ(sl[usize()], u8(7));
    as<io::BufRead>(cur).consume(usize(2));
    EXPECT_EQ(cur.position(), u64(2));
}

// ── Cursor<slice<u8>> ─────────────────────────────────────────────────────

TEST(Io, CursorSliceRead) {
    const byte data[] = { byte { 10 }, byte { 20 }, byte { 30 } };
    [[unsafe]] {
        auto sl  = slice<u8>::from_raw_parts(data, usize(3));
        auto cur = io::Cursor<slice<u8>>(sl);
        byte buf[2] {};
        auto res = as<io::Read>(cur).read(logical_bytes(buf));
        EXPECT_TRUE(res.is_ok());
        EXPECT_EQ(u8::from_byte(buf[0]), u8(10));
        EXPECT_EQ(u8::from_byte(buf[1]), u8(20));
        EXPECT_EQ(cur.position(), u64(2));
    }
}

TEST(Io, CursorReadAtKeepsPosition) {
    auto borrowed = io::Cursor("abcdef"_bytes);
    auto owned    = io::Cursor(native_bytes("abcdef"_bytes));
    auto check    = [](auto const& cursor) {
        byte output[3] {};
        EXPECT_TRUE(io::read_exact_at(cursor, logical_bytes(output), u64(3)).is_ok());
        EXPECT_TRUE(logical_bytes(output).as_ref() == "def"_bytes);
        EXPECT_EQ(as<io::ReadAt>(cursor).read_at(logical_bytes(output), u64::MAX).unwrap(),
                  usize());
        EXPECT_EQ(cursor.position(), u64(1));
    };
    borrowed.set_position(u64(1));
    owned.set_position(u64(1));
    check(borrowed);
    check(owned);
}

// ── BufReader ─────────────────────────────────────────────────────────────

TEST(Io, BufReaderBasic) {
    // Use Cursor<Vec<u8>> as the inner reader.
    Vec<u8> v = Vec<u8>::with_capacity(usize(6));
    for (u8 value : { u8(1), u8(2), u8(3), u8(4), u8(5), u8(6) }) {
        v.push(rstd::move(value));
    }
    auto inner = io::Cursor<Vec<u8>>(rstd::move(v));
    auto br    = io::BufReader<io::Cursor<Vec<u8>>>(rstd::move(inner), usize(4));
    byte buf[6] {};
    // First read — fills internal 4-byte buffer, returns 4
    auto r1 = as<io::Read>(br).read(logical_bytes(buf));
    EXPECT_TRUE(r1.is_ok());
    usize n1 = r1.unwrap_unchecked();
    EXPECT_GT(n1, usize(0));
    EXPECT_LE(n1, usize(6));
    EXPECT_EQ(u8::from_byte(buf[0]), u8(1));
}

TEST(Io, BufReaderFillBuf) {
    Vec<u8> v = Vec<u8>::with_capacity(usize(3));
    for (u8 b : { u8(11), u8(22), u8(33) }) v.push(rstd::move(b));
    auto inner = io::Cursor<Vec<u8>>(rstd::move(v));
    auto br    = io::BufReader<io::Cursor<Vec<u8>>>(rstd::move(inner), usize(8));
    auto res   = as<io::BufRead>(br).fill_buf();
    EXPECT_TRUE(res.is_ok());
    auto sl = res.unwrap_unchecked();
    EXPECT_GE(sl.len(), usize(3));
    EXPECT_EQ(sl[usize()], u8(11));
    as<io::BufRead>(br).consume(usize(1));
}

TEST(Io, BufReaderPeeksAcrossShortReadsWithoutConsuming) {
    using Input = ::alloc::boxed::Box<dyn<io::Read>>;
    auto reader = io::BufReader(Input::make(ShortRead { "abcdef"_bytes }), usize(4));

    auto oversized = reader.peek_prefix(usize(5));
    ASSERT_TRUE(oversized.is_err());
    EXPECT_EQ(oversized.unwrap_err().kind(), ErrorKind { ErrorKind::InvalidInput });
    EXPECT_TRUE(reader.peek_prefix(usize()).unwrap().is_empty());

    auto failure = reader.peek_prefix(usize(3));
    ASSERT_TRUE(failure.is_err());
    EXPECT_EQ(failure.unwrap_err().kind(), ErrorKind { ErrorKind::TimedOut });
    EXPECT_TRUE(reader.buffer() == "ab"_bytes);
    EXPECT_TRUE(reader.peek_prefix(usize(3)).unwrap() == "abc"_bytes);
    EXPECT_TRUE(reader.peek_prefix(usize(1)).unwrap() == "a"_bytes);

    as<io::BufRead>(reader).consume(usize(1));
    EXPECT_TRUE(reader.peek_prefix(usize(4)).unwrap() == "bcde"_bytes);
    byte output[3] {};
    auto read = io::read_exact(reader, logical_bytes(output));
    ASSERT_TRUE(read.is_ok());
    EXPECT_TRUE(logical_bytes(output).as_ref() == "bcd"_bytes);
    EXPECT_TRUE(reader.peek_prefix(usize(4)).unwrap() == "ef"_bytes);
    EXPECT_TRUE(reader.peek_prefix(usize(2)).unwrap() == "ef"_bytes);
}

TEST(Io, ReadToEndLimitedBoundsAppendsAndDistinguishesEof) {
    auto exact  = io::Cursor("bc"_bytes);
    auto output = native_bytes("a"_bytes);
    EXPECT_EQ(io::read_to_end_limited(exact, output, usize(3)).unwrap(), usize(2));
    EXPECT_TRUE(output.as_slice() == "abc"_bytes);
    EXPECT_EQ(exact.position(), u64(2));

    auto longer = io::Cursor("defghijk"_bytes);
    auto limit  = io::read_to_end_limited(longer, output, usize(6));
    ASSERT_TRUE(limit.is_err());
    EXPECT_EQ(limit.unwrap_err().kind(), ErrorKind { ErrorKind::FileTooLarge });
    EXPECT_TRUE(output.as_slice() == "abcdef"_bytes);
    EXPECT_LE(output.capacity(), usize(6));
    EXPECT_EQ(longer.position(), u64(4));
}

TEST(Io, ReadToEndLimitedPreservesProgressOnFailure) {
    ShortRead source { "abcdef"_bytes };
    Vec<u8>   output;
    auto      partial = io::read_to_end_limited(source, output, usize(6));
    ASSERT_TRUE(partial.is_err());
    EXPECT_EQ(partial.unwrap_err().kind(), ErrorKind { ErrorKind::TimedOut });
    EXPECT_TRUE(output.as_slice() == "ab"_bytes);
    EXPECT_EQ(io::read_to_end_limited(source, output, usize(6)).unwrap(), usize(4));
    EXPECT_TRUE(output.as_slice() == "abcdef"_bytes);
}

TEST(Io, ReadToEndLimitedReportsAllocationFailure) {
    using Budget = rstd::alloc::BudgetAllocator<>;
    auto output  = Vec<u8, Budget>::make_in(Budget::try_make(usize(1)).unwrap());
    ASSERT_TRUE(output.try_reserve_exact(usize(1)).is_ok());
    output.push(u8('x'));

    auto input  = io::Cursor("ab"_bytes);
    auto result = io::read_to_end_limited(input, output, usize(3));
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().kind(), ErrorKind { ErrorKind::OutOfMemory });
    EXPECT_TRUE(output.as_slice() == "x"_bytes);
}

// ── BufWriter ─────────────────────────────────────────────────────────────

TEST(Io, BufWriterBasic) {
    // Use Cursor<Vec<u8>> as sink.
    auto sink_cur = io::Cursor<Vec<u8>>(Vec<u8>::with_capacity(usize()));
    auto bw       = io::BufWriter<io::Cursor<Vec<u8>>>(rstd::move(sink_cur), usize(8));
    auto res      = as<io::Write>(bw).write("abc"_bytes);
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(3));
    // Flush to push data to inner.
    auto fres = as<io::Write>(bw).flush();
    EXPECT_TRUE(fres.is_ok());
}

TEST(Io, WriteAllThroughBorrowedTraitObject) {
    auto sink   = io::Cursor(Vec<u8>());
    auto writer = dyn<io::Write>::from_ref(sink);
    EXPECT_TRUE(io::write_all(*writer, "abc"_bytes).is_ok());
    EXPECT_TRUE(writer->flush().is_ok());
    EXPECT_TRUE(sink.get_ref().as_slice() == "abc"_bytes);
}

// ── Empty / Repeat / Sink ─────────────────────────────────────────────────

TEST(Io, EmptyRead) {
    auto e = io::empty_io();
    byte buf[4] {};
    auto res = as<io::Read>(e).read(logical_bytes(buf));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(0));
}

TEST(Io, EmptyWrite) {
    auto e   = io::empty_io();
    auto res = as<io::Write>(e).write("x"_bytes);
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(1));
}

TEST(Io, RepeatRead) {
    auto r = io::repeat(u8(0xAB));
    byte buf[4] {};
    auto res = as<io::Read>(r).read(logical_bytes(buf));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(4));
    [[unsafe]] {
        for (rstd::size_t i = 0; i < 4; ++i) EXPECT_EQ(u8::from_byte(buf[i]), u8(0xAB));
    }
}

TEST(Io, SinkWrite) {
    const byte msg[] { byte { 1 }, byte { 2 }, byte { 3 } };
    auto       s   = io::sink();
    auto       res = as<io::Write>(s).write(logical_bytes(msg));
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), usize(3));
}

// ── copy() ────────────────────────────────────────────────────────────────

TEST(Io, CopyAll) {
    // Source: Cursor over 5 bytes
    Vec<u8> src_v = Vec<u8>::with_capacity(usize(5));
    for (u8 b : { u8(1), u8(2), u8(3), u8(4), u8(5) }) src_v.push(rstd::move(b));
    auto src = io::Cursor<Vec<u8>>(rstd::move(src_v));
    // Dest: Cursor<Vec<u8>> starting empty
    auto dst = io::Cursor<Vec<u8>>(Vec<u8>::with_capacity(usize()));
    auto res = io::copy(src, dst);
    EXPECT_TRUE(res.is_ok());
    EXPECT_EQ(res.unwrap_unchecked(), u64(5));
    EXPECT_EQ(dst.get_ref().len(), usize(5));
    EXPECT_EQ(dst.get_ref()[usize()], u8(1));
    EXPECT_EQ(dst.get_ref()[usize(4)], u8(5));
}
