// SPDX-FileCopyrightText: 2026 The Naja verilog authors <https://github.com/keplertech/naja-verilog/blob/main/AUTHORS>
//
// SPDX-License-Identifier: Apache-2.0

#ifndef __VERILOG_FILE_H_
#define __VERILOG_FILE_H_

#include <filesystem>
#include <istream>
#include <memory>

namespace naja { namespace verilog {

// True if the file starts with gzip's magic bytes, whatever its extension.
bool isGzipFile(const std::filesystem::path& path);

// Opens a Verilog source for reading: plain text as is, gzip-compressed
// (e.g. design.v.gz) decompressed as it is read. Returns nullptr if the
// file can't be opened.
std::unique_ptr<std::istream> openVerilogFile(const std::filesystem::path& path);

// Throws a VerilogException if reading a stream openVerilogFile() returned
// failed (a truncated or corrupt gzip file), which otherwise looks like the
// end of the input: call it once the stream is read, and before reporting
// an error found in what was read.
void checkVerilogFile(const std::istream& stream, const std::filesystem::path& path);

}} // namespace verilog // namespace naja

#endif // __VERILOG_FILE_H_
