// SPDX-FileCopyrightText: 2026 The Naja verilog authors <https://github.com/keplertech/naja-verilog/blob/main/AUTHORS>
//
// SPDX-License-Identifier: Apache-2.0

#include "VerilogFile.h"

#include <fstream>
#include <streambuf>
#include <string>

#include <zlib.h>

#include "VerilogException.h"

namespace naja { namespace verilog {

namespace {

// A read-only stream buffer inflating a gzip file a chunk at a time, so the
// file is never held whole in memory. inflate() is driven directly rather
// than through gzread(): it says exactly where a gzip member ends, so a file
// cut short is an error with every zlib version (some report it from
// gzread(), others as a plain end of file). Members concatenated in one file
// (as `cat a.gz b.gz` makes) are read one after the other.
class GzipStreamBuf: public std::streambuf {
  public:
    explicit GzipStreamBuf(const std::filesystem::path& path):
      file_(path, std::ios::binary) {
      if (inflateInit2(&stream_, 16 + MAX_WBITS) != Z_OK) {
        error_ = "cannot initialize zlib"; //LCOV_EXCL_LINE
      }
    }
    ~GzipStreamBuf() override { inflateEnd(&stream_); }
    GzipStreamBuf(const GzipStreamBuf&) = delete;
    GzipStreamBuf& operator=(const GzipStreamBuf&) = delete;

    bool isOpen() const { return file_.is_open(); }
    const std::string& error() const { return error_; }

  protected:
    int_type underflow() override {
      if (gptr() < egptr()) {
        return traits_type::to_int_type(*gptr());
      }
      while (error_.empty() and not finished_) {
        if (stream_.avail_in == 0 and not refill()) {
          if (inMember_) {
            error_ = "unexpected end of file";
          }
          finished_ = true;
          break;
        }
        if (not inMember_) {
          // A member starts: reset the state the previous one left.
          if (inflateReset(&stream_) != Z_OK) {
            error_ = "cannot reset zlib"; //LCOV_EXCL_LINE
            break; //LCOV_EXCL_LINE
          }
          inMember_ = true;
        }
        stream_.next_out = reinterpret_cast<Bytef*>(out_);
        stream_.avail_out = kBufferSize;
        int ret = inflate(&stream_, Z_NO_FLUSH);
        if (ret == Z_STREAM_END) {
          inMember_ = false;
        } else if (ret != Z_OK and ret != Z_BUF_ERROR) {
          error_ = stream_.msg ? stream_.msg : "invalid compressed data";
          break;
        }
        auto produced = kBufferSize - stream_.avail_out;
        if (produced > 0) {
          setg(out_, out_, out_ + produced);
          return traits_type::to_int_type(*gptr());
        }
      }
      return traits_type::eof();
    }

  private:
    bool refill() {
      file_.read(in_, kBufferSize);
      auto count = file_.gcount();
      if (count <= 0) {
        return false;
      }
      stream_.next_in = reinterpret_cast<Bytef*>(in_);
      stream_.avail_in = static_cast<uInt>(count);
      return true;
    }

    static constexpr unsigned kBufferSize = 1 << 16;
    std::ifstream file_;
    z_stream stream_ {};
    bool inMember_ {false};
    bool finished_ {false};
    std::string error_ {};
    char in_[kBufferSize];
    char out_[kBufferSize];
};

class GzipStream: public std::istream {
  public:
    explicit GzipStream(const std::filesystem::path& path):
      std::istream(nullptr), buf_(path) { rdbuf(&buf_); }
    bool isOpen() const { return buf_.isOpen(); }
    const std::string& error() const { return buf_.error(); }
  private:
    GzipStreamBuf buf_;
};

} // namespace

bool isGzipFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  unsigned char magic[2] = {0, 0};
  file.read(reinterpret_cast<char*>(magic), 2);
  return file.gcount() == 2 && magic[0] == 0x1f && magic[1] == 0x8b;
}

std::unique_ptr<std::istream> openVerilogFile(const std::filesystem::path& path) {
  if (isGzipFile(path)) {
    auto stream = std::make_unique<GzipStream>(path);
    if (not stream->isOpen()) {
      return nullptr; //LCOV_EXCL_LINE
    }
    return stream;
  }
  auto file = std::make_unique<std::ifstream>(path);
  if (not file->good()) {
    return nullptr;
  }
  return file;
}

void checkVerilogFile(const std::istream& stream, const std::filesystem::path& path) {
  // A read error ends a gzip stream's input as if at its end (flex's scanner
  // reads through the stream's buffer alone, so an exception thrown there
  // would never reach the caller): report it once the input is read.
  if (auto gzip = dynamic_cast<const GzipStream*>(&stream)) {
    if (not gzip->error().empty()) {
      throw VerilogException(
        path.string() + ": failed to decompress gzip input: " + gzip->error());
    }
  }
}

}} // namespace verilog // namespace naja
