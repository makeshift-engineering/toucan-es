// Golden corpus runner. tests/CMakeLists.txt adds one ctest test per case
// directory under spec/testdata/recordbatch/ and spec/testdata/segments/,
// passing that directory as the only argument. Without an argument there is no
// corpus yet, and the run reports itself as skipped.
//
// The checks themselves (decode every batch and compare it with expected.json,
// re-encode uncompressed batches byte for byte, reject the negative cases) need
// the record batch codec in src/codec. Until it exists, a case only has to be
// well formed, and is then reported as skipped. The rules are in "Golden corpus"
// in docs/contracts/record-batch.md.

#include <gtest/gtest.h>

#include <filesystem>
#include <iostream>

namespace {

std::filesystem::path case_dir;  // set once, in main

TEST(Golden, Case) {
  if (case_dir.empty()) {
    GTEST_SKIP() << "the golden corpus has no cases yet";
  }
  ASSERT_TRUE(std::filesystem::is_regular_file(case_dir / "expected.json"))
      << case_dir.string() << " has no expected.json";
  GTEST_SKIP() << "not checked yet: needs the record batch codec (src/codec)";
}

}  // namespace

int main(int argc, char** argv) {
  testing::InitGoogleTest(&argc, argv);
  if (argc > 2) {
    std::cerr << "usage: tstore_golden_tests [<case directory>]\n";
    return 2;
  }
  if (argc == 2) {
    case_dir = argv[1];
    if (!std::filesystem::is_directory(case_dir)) {
      std::cerr << case_dir.string() << " is not a directory\n";
      return 2;
    }
  }
  return RUN_ALL_TESTS();
}
