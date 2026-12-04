// SPDX-FileCopyrightText: 2026 The Naja verilog authors <https://github.com/keplertech/naja-verilog/blob/main/AUTHORS>
//
// SPDX-License-Identifier: Apache-2.0

#include "gtest/gtest.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <zlib.h>

#include "VerilogConstructor.h"
#include "VerilogException.h"
#include "VerilogFile.h"

using namespace naja::verilog;

#include "VerilogConstructorTest.h"

#ifndef NAJA_VERILOG_BENCHMARKS
#define NAJA_VERILOG_BENCHMARKS "Undefined"
#endif

namespace {

std::filesystem::path benchmarks() {
  return std::filesystem::path(NAJA_VERILOG_BENCHMARKS);
}

std::string readText(const std::filesystem::path& path) {
  std::ifstream file(path);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

// A fresh directory for this test's files.
std::filesystem::path scratchDir(const std::string& name) {
  auto dir = std::filesystem::temp_directory_path() / ("naja_verilog_gzip_" + name);
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

void writeGzip(const std::filesystem::path& path, const std::string& text) {
  gzFile file = gzopen(path.string().c_str(), "wb");
  ASSERT_NE(nullptr, file);
  ASSERT_EQ(static_cast<int>(text.size()),
            gzwrite(file, text.data(), static_cast<unsigned>(text.size())));
  ASSERT_EQ(Z_OK, gzclose(file));
}

std::string readAll(std::istream& stream) {
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

} // namespace

TEST(NajaVerilogTestGzip, multipleFiles) {
  auto dir = scratchDir("multiple");
  VerilogConstructor::Paths paths;
  for (const char* name: {"mod0.v", "mod1.v", "top.v"}) {
    auto path = dir / (std::string(name) + ".gz");
    writeGzip(path, readText(benchmarks() / "multifiles" / name));
    paths.push_back(path);
  }
  VerilogConstructorTest constructor;
  constructor.parse(paths);
  ASSERT_EQ(3, constructor.modules_.size());
  EXPECT_EQ("mod0", constructor.modules_[0]->identifier_.name_);
  EXPECT_EQ("mod1", constructor.modules_[1]->identifier_.name_);
  EXPECT_EQ("top", constructor.modules_[2]->identifier_.name_);

  constructor.setFirstPass(false);
  constructor.parse(paths);
  ASSERT_EQ(2, constructor.modules_[2]->instances_.size());
  EXPECT_EQ(paths.back().string(), constructor.getCurrentPath());
}

TEST(NajaVerilogTestGzip, detectedByContentNotExtension) {
  auto dir = scratchDir("content");
  auto compressed = dir / "test1.v";
  auto text = readText(benchmarks() / "test1.v");
  writeGzip(compressed, text);
  EXPECT_TRUE(isGzipFile(compressed));
  EXPECT_FALSE(isGzipFile(benchmarks() / "test1.v"));
  auto stream = openVerilogFile(compressed);
  ASSERT_NE(nullptr, stream);
  EXPECT_EQ(text, readAll(*stream));

  VerilogConstructorTest plain;
  plain.parse(benchmarks() / "test1.v");
  VerilogConstructorTest unzipped;
  unzipped.parse(compressed);
  ASSERT_EQ(plain.modules_.size(), unzipped.modules_.size());
  for (size_t i = 0; i < plain.modules_.size(); ++i) {
    EXPECT_EQ(plain.modules_[i]->identifier_.name_, unzipped.modules_[i]->identifier_.name_);
  }
}

TEST(NajaVerilogTestGzip, largerThanOneBuffer) {
  // Several of the stream's 64 KiB chunks, so reads cross chunk boundaries.
  std::string text;
  for (int i = 0; i < 5000; ++i) {
    text += "module m" + std::to_string(i) + "(input a, output b);\nendmodule\n";
  }
  ASSERT_GT(text.size(), 3u << 16);
  auto path = scratchDir("large") / "many.v.gz";
  writeGzip(path, text);
  VerilogConstructorTest constructor;
  constructor.parse(path);
  ASSERT_EQ(5000, constructor.modules_.size());
  EXPECT_EQ("m4999", constructor.modules_.back()->identifier_.name_);
}

TEST(NajaVerilogTestGzip, preprocessedWithGzipInclude) {
  auto dir = scratchDir("include");
  writeGzip(dir / "inc.vh.gz", "`define MSB 3\nmodule inc_mod(input [`MSB:0] a);\nendmodule\n");
  writeGzip(dir / "top.v.gz", "`include \"inc.vh.gz\"\nmodule top(input [`MSB:0] i);\nendmodule\n");
  VerilogConstructorTest constructor;
  constructor.setPreprocessEnabled(true);
  constructor.parse(dir / "top.v.gz");
  ASSERT_EQ(2, constructor.modules_.size());
  EXPECT_EQ("inc_mod", constructor.modules_[0]->identifier_.name_);
  EXPECT_EQ("top", constructor.modules_[1]->identifier_.name_);
}

TEST(NajaVerilogTestGzip, truncatedFileIsAnError) {
  auto dir = scratchDir("truncated");
  auto whole = dir / "whole.v.gz";
  // Fixed-width names: a name cut short by the truncation can't be the
  // name of a module read before it.
  std::string text;
  for (int i = 0; i < 200; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "mod_%04d_x", i);
    text += std::string("module ") + name + "(input a, output b);\nendmodule\n";
  }
  writeGzip(whole, text);
  auto size = std::filesystem::file_size(whole);
  auto truncated = dir / "truncated.v.gz";
  std::filesystem::copy_file(whole, truncated);
  std::filesystem::resize_file(truncated, size / 2);
  VerilogConstructorTest constructor;
  try {
    constructor.parse(truncated);
    FAIL() << "a truncated file must not parse";
  } catch (const VerilogException& e) {
    EXPECT_NE(std::string::npos, std::string(e.what()).find("failed to decompress gzip input"))
      << e.what();
  }

  // The same through the preprocessor, which reads the file itself.
  VerilogConstructorTest preprocessed;
  preprocessed.setPreprocessEnabled(true);
  EXPECT_THROW(preprocessed.parse(truncated), VerilogException);
}

TEST(NajaVerilogTestGzip, corruptDataIsAnError) {
  auto dir = scratchDir("corrupt");
  auto path = dir / "corrupt.v.gz";
  writeGzip(path, readText(benchmarks() / "test1.v"));
  {
    // Damage the deflate data after the 10-byte header.
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    file.seekp(12);
    const char junk[8] = {'\xff', '\xff', '\xff', '\xff', '\xff', '\xff', '\xff', '\xff'};
    file.write(junk, sizeof(junk));
  }
  VerilogConstructorTest constructor;
  EXPECT_THROW(constructor.parse(path), VerilogException);
}

TEST(NajaVerilogTestGzip, concatenatedMembers) {
  // `cat a.v.gz b.v.gz > ab.v.gz` is one valid gzip file of both texts.
  auto dir = scratchDir("members");
  writeGzip(dir / "a.v.gz", "module a(input i);\nendmodule\n");
  writeGzip(dir / "b.v.gz", "module b(input i);\nendmodule\n");
  {
    std::ofstream both(dir / "ab.v.gz", std::ios::binary);
    for (const char* name: {"a.v.gz", "b.v.gz"}) {
      std::ifstream part(dir / name, std::ios::binary);
      both << part.rdbuf();
    }
  }
  VerilogConstructorTest constructor;
  constructor.parse(dir / "ab.v.gz");
  ASSERT_EQ(2, constructor.modules_.size());
  EXPECT_EQ("a", constructor.modules_[0]->identifier_.name_);
  EXPECT_EQ("b", constructor.modules_[1]->identifier_.name_);
}
