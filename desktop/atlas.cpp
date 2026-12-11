#include "atlas.hpp"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace geography {
namespace {

class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : input_(path, std::ios::binary) {
        char magic[4]{};
        input_.read(magic, 4);
        if (!input_ || std::string_view(magic, sizeof(magic)) != "GCA1") {
            throw std::runtime_error("The offline atlas could not be loaded.");
        }
    }

    template<class T> T number() {
        T value{};
        if (!input_.read(reinterpret_cast<char*>(&value), sizeof(value))) {
            throw std::runtime_error("Incomplete atlas data.");
        }
        return value;
    }

    unsigned count(unsigned limit = 1000000) {
        const auto value = number<std::uint32_t>();
        if (value > limit) throw std::runtime_error("Invalid atlas count.");
        return value;
    }

    std::wstring text() {
        std::string utf8(count(), '\0');
        if (utf8.empty()) return {};
        if (!input_.read(utf8.data(), static_cast<std::streamsize>(utf8.size()))) {
            throw std::runtime_error("Incomplete atlas text.");
        }
        const int size = static_cast<int>(utf8.size());
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size, nullptr, 0);
        if (!length) throw std::runtime_error("Invalid atlas text encoding.");
        std::wstring result(length, L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size, result.data(), length);
        return result;
    }

    Point point() { return {number<float>(), number<float>()}; }

private:
    std::ifstream input_;
};

Ring readRing(Reader& reader, const std::vector<Ring>& arcs) {
    Ring ring;
    const auto count = reader.count();
    for (unsigned i = 0; i < count; ++i) {
        const auto reference = reader.number<std::int32_t>();
        const auto index = static_cast<std::size_t>(reference < 0 ? ~reference : reference);
        if (index >= arcs.size()) throw std::runtime_error("Atlas references an unknown border.");
        const Ring& arc = arcs[index];
        const auto skip = static_cast<std::ptrdiff_t>(!ring.empty());
        if (reference < 0) ring.insert(ring.end(), arc.rbegin() + skip, arc.rend());
        else ring.insert(ring.end(), arc.begin() + skip, arc.end());
    }
    if (ring.size() < 4 || ring.front().x != ring.back().x || ring.front().y != ring.back().y) {
        throw std::runtime_error("Atlas polygon is open.");
    }
    ring.pop_back();
    return ring;
}

double area(const Ring& ring) {
    double result = 0;
    Point previous = ring.back();
    for (const auto point : ring) {
        result += static_cast<double>(previous.x) * point.y - static_cast<double>(point.x) * previous.y;
        previous = point;
    }
    return std::abs(result);
}

Place readPlace(Reader& reader, const std::vector<Ring>& arcs) {
    Place place;
    place.name = reader.text();
    place.continent = reader.text();
    place.country = reader.text();
    place.capital = reader.text();
    place.flag = reader.text();
    place.summary = reader.text();
    place.description = reader.text();
    place.authored = reader.number<std::uint8_t>() != 0;
    place.quiz = reader.number<std::uint8_t>() != 0;
    place.capitalPosition = reader.point();
    double largest = -1;
    const auto polygons = reader.count();
    for (unsigned p = 0; p < polygons; ++p) {
        const auto rings = reader.count();
        for (unsigned r = 0; r < rings; ++r) {
            Ring ring = readRing(reader, arcs);
            Bounds bounds;
            for (const Point point : ring) {
                place.bounds.include(point);
                bounds.include(point);
            }
            if (r == 0) {
                const double size = area(ring);
                const bool isCapitalPolygon = place.hasPin() && bounds.contains(place.capitalPosition);
                if (isCapitalPolygon || size > largest) {
                    place.focus = bounds;
                    largest = isCapitalPolygon ? std::numeric_limits<double>::infinity() : size;
                }
            }
            place.rings.push_back(std::move(ring));
        }
    }
    if (place.rings.empty()) throw std::runtime_error("Atlas territory has no geometry.");
    return place;
}

} // namespace

void Bounds::include(Point point) {
    left = std::min(left, point.x);
    right = std::max(right, point.x);
    bottom = std::min(bottom, point.y);
    top = std::max(top, point.y);
}

bool Bounds::contains(Point point) const {
    return point.x >= left && point.x <= right && point.y >= bottom && point.y <= top;
}

Point Bounds::center() const { return {(left + right) / 2, (top + bottom) / 2}; }

bool Place::contains(Point point) const {
    if (!bounds.contains(point)) return false;
    bool inside = false;
    for (const Ring& ring : rings) {
        Point previous = ring.back();
        for (const Point current : ring) {
            if ((current.y > point.y) != (previous.y > point.y)) {
                const float crossing = (previous.x - current.x) * (point.y - current.y) /
                    (previous.y - current.y) + current.x;
                if (point.x < crossing) inside = !inside;
            }
            previous = current;
        }
    }
    return inside;
}

Atlas Atlas::load(const std::filesystem::path& path) {
    Reader reader(path);
    Atlas atlas;
    const auto count = reader.count(512);
    atlas.layers.reserve(count);
    for (unsigned layerId = 0; layerId < count; ++layerId) {
        Layer layer;
        layer.id = reader.text();
        layer.regional = reader.number<std::uint8_t>() != 0;
        const auto arcs = reader.count();
        layer.arcs.reserve(arcs);
        for (unsigned i = 0; i < arcs; ++i) {
            const auto points = reader.count();
            if (points < 2) throw std::runtime_error("Atlas border has fewer than two vertices.");
            Ring arc;
            arc.reserve(points);
            for (unsigned p = 0; p < points; ++p) arc.push_back(reader.point());
            layer.arcs.push_back(std::move(arc));
        }
        const auto places = reader.count();
        layer.places.reserve(places);
        for (unsigned i = 0; i < places; ++i) layer.places.push_back(readPlace(reader, layer.arcs));
        atlas.layers.push_back(std::move(layer));
    }
    if (atlas.layers.empty()) throw std::runtime_error("The atlas has no map layers.");
    return atlas;
}

bool matchesText(std::wstring_view text, std::wstring_view query) {
    if (text.empty() || query.empty()) return false;
    return FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE | NORM_IGNORENONSPACE,
        text.data(), static_cast<int>(text.size()), query.data(), static_cast<int>(query.size()),
        nullptr, nullptr, nullptr, 0) >= 0;
}

} // namespace geography
