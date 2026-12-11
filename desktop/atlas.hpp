#pragma once

#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace geography {

struct Point {
    float x{};
    float y{};
};

struct Bounds {
    float left{std::numeric_limits<float>::infinity()};
    float bottom{std::numeric_limits<float>::infinity()};
    float right{-std::numeric_limits<float>::infinity()};
    float top{-std::numeric_limits<float>::infinity()};

    void include(Point point);
    [[nodiscard]] bool contains(Point point) const;
    [[nodiscard]] Point center() const;
    [[nodiscard]] float width() const { return right - left; }
    [[nodiscard]] float height() const { return top - bottom; }
};

using Ring = std::vector<Point>;

struct Place {
    std::wstring name, continent, country, capital, flag, summary, description;
    bool authored{};
    bool quiz{};
    Point capitalPosition{999, 999};
    std::vector<Ring> rings;
    Bounds bounds, focus;

    [[nodiscard]] bool hasPin() const { return capitalPosition.y <= 90; }
    [[nodiscard]] bool contains(Point point) const;
    [[nodiscard]] Point labelPosition() const { return hasPin() ? capitalPosition : focus.center(); }
};

struct Layer {
    std::wstring id;
    bool regional{};
    std::vector<Ring> arcs;
    std::vector<Place> places;
};

struct Atlas {
    std::vector<Layer> layers;

    static Atlas load(const std::filesystem::path& path);
};

bool matchesText(std::wstring_view text, std::wstring_view query);

} // namespace geography
