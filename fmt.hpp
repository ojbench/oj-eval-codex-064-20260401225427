#pragma once
#include <array>
#include <concepts>
#include <cstddef>
#include <exception>
#include <ostream>
#include <sstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace sjtu {

using sv_t = std::string_view;

struct format_error : std::exception {
    const char *msg;
    format_error(const char *m = "invalid format") : msg(m) {}
    const char *what() const noexcept override { return msg; }
};

template <typename Tp>
struct formatter;

struct format_info {
    inline static constexpr auto npos = static_cast<std::size_t>(-1);
    std::size_t position;
    std::size_t consumed;
};

consteval auto find_specifier(sv_t &fmt) -> bool {
    do {
        if (const auto next = fmt.find('%'); next == sv_t::npos) {
            return false;
        } else if (next + 1 == fmt.size()) {
            throw format_error{"missing specifier after '%'"};
        } else if (fmt[next + 1] == '%') {
            fmt.remove_prefix(next + 2);
        } else {
            fmt.remove_prefix(next + 1);
            return true;
        }
    } while (true);
}

template <typename... Args>
consteval auto compile_time_format_check(sv_t fmt, std::span<format_info> idx) -> void {
    std::size_t n = 0;
    auto parse_fn = [&fmt, &n, idx](const auto &parser) {
        const auto last_pos = fmt.begin();
        if (!find_specifier(fmt)) {
            idx[n++] = {format_info::npos, 0};
            return;
        }
        const auto position = static_cast<std::size_t>(fmt.begin() - last_pos - 1);
        const auto consumed = parser.parse(fmt);
        idx[n++] = {position, consumed};
        if (consumed > 0) {
            fmt.remove_prefix(1);
        } else if (fmt.starts_with("_")) {
            fmt.remove_prefix(1);
        } else {
            throw format_error{"invalid specifier"};
        }
    };
    (parse_fn(formatter<Args>{}), ...);
    if (find_specifier(fmt)) throw format_error{"too many specifiers"};
}

template <typename... Args>
struct format_string {
  public:
    consteval format_string(const char *fmt) : fmt_str(fmt) { compile_time_format_check<Args...>(fmt_str, fmt_idx); }
    constexpr auto get_format() const -> std::string_view { return fmt_str; }
    constexpr auto get_index() const -> std::span<const format_info> { return fmt_idx; }

  private:
    inline static constexpr auto Nm = sizeof...(Args);
    std::string_view fmt_str;
    std::array<format_info, Nm> fmt_idx{};
};

template <typename StrLike>
    requires(
        std::same_as<StrLike, std::string> ||
        std::same_as<StrLike, std::string_view> ||
        std::same_as<StrLike, char *> ||
        std::same_as<StrLike, const char *>)
struct formatter<StrLike> {
    static constexpr auto parse(sv_t fmt) -> std::size_t { return fmt.starts_with("s") ? 1u : 0u; }
    static auto format_to(std::ostream &os, const StrLike &val, sv_t fmt = "s") -> void {
        if (fmt.starts_with("s")) os << std::string_view(val); else throw format_error{};
    }
};

template <typename T>
concept integral_like = std::integral<std::remove_cvref_t<T>>;

template <integral_like T>
struct formatter<T> {
    static constexpr auto parse(sv_t fmt) -> std::size_t { return (fmt.starts_with("d") || fmt.starts_with("u")) ? 1u : 0u; }
    static auto format_to(std::ostream &os, const T &val, sv_t fmt = "d") -> void {
        if (fmt.starts_with("d")) os << static_cast<long long>(val);
        else if (fmt.starts_with("u")) os << static_cast<unsigned long long>(val);
        else throw format_error{};
    }
};

template <typename T>
struct is_vector : std::false_type {};
template <typename U, typename A>
struct is_vector<std::vector<U, A>> : std::true_type {};

template <typename T>
struct default_format_dispatch {
    static void apply(std::ostream &os, const T &v) {
        if constexpr (std::signed_integral<std::remove_cvref_t<T>>) {
            formatter<long long>::format_to(os, static_cast<long long>(v), "d");
        } else if constexpr (std::unsigned_integral<std::remove_cvref_t<T>>) {
            formatter<unsigned long long>::format_to(os, static_cast<unsigned long long>(v), "u");
        } else if constexpr (is_vector<std::remove_cvref_t<T>>::value) {
            os << "[";
            bool first = true;
            for (auto const &x : v) {
                if (!first) os << ",";
                first = false;
                default_format_dispatch<std::remove_cvref_t<decltype(x)>>::apply(os, x);
            }
            os << "]";
        } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, std::string> ||
                             std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
                             std::is_same_v<std::remove_cvref_t<T>, const char *> ||
                             std::is_same_v<std::remove_cvref_t<T>, char *>) {
            formatter<std::string_view>::format_to(os, std::string_view(v), "s");
        } else {
            os << v;
        }
    }
};

template <typename... Args>
using format_string_t = format_string<std::decay_t<Args>...>;

template <typename... Args>
inline auto printf(format_string_t<Args...> fmt, const Args &...args) -> void {
    auto f = fmt.get_format();
    std::ostringstream oss;
    std::ostream &out = oss;
    size_t i = 0;
    size_t argi = 0;
    std::tuple<const Args &...> tup(args...);
    while (i < f.size()) {
        auto pos = f.find('%', i);
        if (pos == std::string::npos) { out << f.substr(i); break; }
        if (pos + 1 >= f.size()) throw format_error{"missing specifier after '%'"};
        if (f[pos + 1] == '%') { out << f.substr(i, pos - i) << '%'; i = pos + 2; continue; }
        out << f.substr(i, pos - i);
        char spec = f[pos + 1];
        i = pos + 2;
        std::apply([&](auto const &...as){
            size_t j = 0;
            ((j==argi ? ([&]{
                if (spec=='s') formatter<std::string_view>::format_to(out, std::string_view(as), "s");
                else if (spec=='d') formatter<long long>::format_to(out, static_cast<long long>(as), "d");
                else if (spec=='u') formatter<unsigned long long>::format_to(out, static_cast<unsigned long long>(as), "u");
                else if (spec=='_') default_format_dispatch<std::remove_cvref_t<decltype(as)>>::apply(out, as);
                else throw format_error{};
            }(), void()) : void(), ++j), ...);
        }, tup);
        ++argi;
    }
    std::cout << oss.str();
}

} // namespace sjtu
