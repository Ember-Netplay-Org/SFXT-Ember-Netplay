// Shared by SFxT's standalone test executables (as Ember's src/tests/test_support.hxx is by Ember's). A failed check
// names the file, line and expression, then ends the process with exit code 1; CHECK_EQ also prints both values.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <type_traits>

#define CHECK(c)                                                                                       \
	do {                                                                                               \
		if (!(c)) {                                                                                    \
			std::fprintf(stderr, "Check failed at %s:%d: %s\n", __FILE__, __LINE__, #c);               \
			std::exit(1);                                                                              \
		}                                                                                              \
	} while (false)

#define CHECK_EQ(a, b)                                                                                 \
	do {                                                                                               \
		const auto& sfxtCheckA = (a);                                                                  \
		const auto& sfxtCheckB = (b);                                                                  \
		if (!(sfxtCheckA == sfxtCheckB)) {                                                             \
			std::fprintf(stderr, "Check failed at %s:%d: %s == %s (%s vs %s)\n", __FILE__, __LINE__, #a, #b, \
				sfxt_test::Show(sfxtCheckA).c_str(), sfxt_test::Show(sfxtCheckB).c_str());               \
			std::exit(1);                                                                              \
		}                                                                                              \
	} while (false)

// SFXT_TEST_DATA_DIR is tests/data, set by tests/CMakeLists.txt for every test target.
#ifndef SFXT_TEST_DATA_DIR
#define SFXT_TEST_DATA_DIR "tests/data"
#endif

namespace sfxt_test {

template <typename T>
std::string Show(const T& value) {
	if constexpr (std::is_enum_v<T>) {
		return std::to_string(static_cast<long long>(value));
	} else if constexpr (std::is_arithmetic_v<T>) {
		std::ostringstream out;
		out << +value;
		return out.str();
	} else if constexpr (std::is_convertible_v<const T&, std::string>) {
		return "\"" + std::string(value) + "\"";
	} else {
		return "<value>";
	}
}

inline std::string DataPath(const char* name) { return std::string(SFXT_TEST_DATA_DIR) + "/" + name; }

} // namespace sfxt_test
