#include "atlas.hpp"
#include "quiz.hpp"

#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <commctrl.h>
#include <richedit.h>
#include <shellapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
using geography::Atlas;
using geography::Bounds;
using geography::Layer;
using geography::Mode;
using geography::Place;
using geography::Point;
using geography::Ring;
using namespace Gdiplus;
namespace fs = std::filesystem;

constexpr int idScope = 100, idMode = 101, idSearch = 102, idResults = 103;
constexpr int idNext = 104, idZoomIn = 105, idZoomOut = 106, idFit = 107, idPlace = 108;
constexpr int idScopePlace = 109, idDivision = 110, idPicker = 111, idRandom = 112;
constexpr int idCredits = 113, idCapitalLocation = 114;
constexpr int idChoice = 120;
constexpr UINT_PTR idCamera = 1;
constexpr int mapTop = 122;
constexpr int selectorTop = 83;
constexpr std::array selectorWidths{145, 132, 245, 245};
constexpr wchar_t windowClass[] = L"GeographyChallengeWindow";
constexpr std::array modeLabels{L"Learn", L"Find on map", L"Capitals quiz", L"Flags quiz"};
constexpr std::array scopeLabels{L"World", L"Continents", L"Countries"};
const Color shell(14, 24, 35), header(18, 31, 44), panel(25, 40, 53), sea(22, 45, 62);
const Color ink(234, 242, 246), muted(168, 189, 201), line(53, 78, 92), accent(118, 220, 188);
const Color land(53, 113, 106), fadedLand(38, 68, 75), selectedLand(233, 188, 99), selectedEdge(255, 226, 159);
const Color good(128, 222, 172), bad(254, 163, 146);

COLORREF rgb(Color c) { return RGB(c.GetR(), c.GetG(), c.GetB()); }

void print(Graphics& g, const std::wstring& value, RectF area, float px, Color color,
           bool bold = false, bool wrap = false) {
    Font font(L"Segoe UI", px, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    SolidBrush brush(color);
    StringFormat format;
    format.SetTrimming(StringTrimmingEllipsisWord);
    if (!wrap) format.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(value.c_str(), static_cast<int>(value.size()), &font, area, &format, &brush);
}

void fill(Graphics& g, Color color, const RectF& r) {
    SolidBrush brush(color);
    g.FillRectangle(&brush, r);
}

RectF rectangle(const RECT& r) {
    return {static_cast<float>(r.left), static_cast<float>(r.top),
            static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top)};
}

void append(GraphicsPath& path, const Ring& ring, bool closed) {
    std::vector<PointF> points;
    points.reserve(ring.size());
    for (auto point : ring) points.emplace_back(point.x, point.y);
    path.StartFigure();
    path.AddLines(points.data(), static_cast<int>(points.size()));
    if (closed) path.CloseFigure();
}

struct Scope {
    std::wstring label{L"World"};
    Bounds extent{-180, -90, 180, 90};
    std::size_t layer{};
    std::optional<std::size_t> place;
    bool continent{};
};

struct Continent { const wchar_t* name; Bounds extent; };
constexpr std::array continents{
    Continent{L"Africa", {-27, -37, 66, 40}}, Continent{L"Antarctica", {-180, -90, 180, -52}},
    Continent{L"Asia", {23, -12, 180, 83}}, Continent{L"Europe", {-26, 33, 65, 74}},
    Continent{L"North America", {-172, 6, -11, 86}}, Continent{L"Oceania", {105, -51, 232, 29}},
    Continent{L"South America", {-92, -58, -30, 15}},
};

enum class ScopeKind { world, continents, countries };
enum class Picker { place, division };
enum class AnswerColor { neutral, correct, wrong };

struct CameraMove {
    Point from, to;
    float fromWidth, fromHeight, toWidth, toHeight;
    ULONGLONG started;
};

class Desktop {
public:
    Desktop(Atlas atlas, fs::path assets)
        : atlas_(std::move(atlas)), assetPath_(std::move(assets)) {}

    bool create(HINSTANCE instance) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = procedure;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.lpszClassName = windowClass;
        RegisterClassExW(&wc);
        hwnd_ = CreateWindowExW(0, windowClass, L"Geography Challenge", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, 1340, 830, nullptr, nullptr, instance, this);
        if (hwnd_) {
            RECT client{};
            GetClientRect(hwnd_, &client);
            layout(client.right, client.bottom);
        }
        return hwnd_ != nullptr;
    }

    int run(int command) {
        ShowWindow(hwnd_, command);
        UpdateWindow(hwnd_);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return static_cast<int>(message.wParam);
    }

    int selfTest() {
        auto expect = [](bool condition, const char* reason) {
            if (!condition) throw std::runtime_error(reason);
        };
        expect(atlas_.layers.size() > 200 && layer().places.size() >= 245, "Missing worldwide or regional coverage");
        expect(geography::matchesText(L"Brasília", L"brasilia"), "Diacritic-tolerant search failed");
        auto shown = [](HWND control) { return (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0; };
        expect(!shown(scopePlaceBox_) && !shown(divisionBox_), "World shows extra scope choices");
        chooseScope(ScopeKind::continents);
        for (std::size_t scope = 0; scope < continents.size(); ++scope) {
            openPicker(Picker::place);
            expect(SendMessageW(picker_, LB_GETCOUNT, 0, 0) == static_cast<LRESULT>(continents.size()),
                "Continent list is incomplete");
            acceptPicker(scope);
            expect(shown(scopePlaceBox_) && !shown(divisionBox_), "Continent shows a division picker");
            expect(!visible_.empty(), "Empty continent");
            expect(std::any_of(visible_.begin(), visible_.end(), [this](auto id) {
                return layer().places[id].authored && !layer().places[id].description.empty();
            }), "Missing continent learning content");
        }
        chooseScope(ScopeKind::world);
        SetWindowTextW(search_, L"Japan");
        expect(!resultsIds_.empty(), "Country search failed");
        acceptSearch(0);
        const Place& japan = layer().places.at(*selected_);
        expect(japan.name == L"Japan" && japan.capital == L"Tokyo" && japan.authored, "Japan study card failed");
        expect(flagFor(japan.flag) != nullptr && japan.contains(japan.capitalPosition), "Flag or map hit test failed");
        expect(shown(randomBox_) && IsWindowEnabled(randomBox_), "Random learning button is unavailable");
        for (int attempt = 0; attempt < 4; ++attempt) {
            const auto previous = selected_;
            clicked(idRandom, BN_CLICKED);
            expect(selected_ && selected_ != previous && layer().places[*selected_].authored &&
                std::abs(layer().places[*selected_].focus.center().x - center_.x) < .01f,
                "Random country did not select and frame a different study card");
        }
        chooseScope(ScopeKind::continents);
        chooseContinent(1);
        expect(!IsWindowEnabled(randomBox_), "Random country is enabled in Antarctica");
        chooseContinent(0);
        clicked(idRandom, BN_CLICKED);
        expect(selected_ && layer().places[*selected_].continent == L"Africa", "Random country left the active continent");
        chooseScope(ScopeKind::continents);
        chooseContinent(5);
        const auto fiji = std::find_if(visible_.begin(), visible_.end(), [this](auto i) {
            return layer().places[i].name == L"Fiji";
        });
        expect(fiji != visible_.end(), "Fiji is missing from the Pacific scope");
        const auto pixel = toPixels(layer().places[*fiji].labelPosition());
        expect(pick({std::lround(pixel.X), std::lround(pixel.Y)}) == *fiji, "Pacific wrap hit test failed");
        chooseScope(ScopeKind::world);
        auto cameraAtTarget = [&] {
            expect(camera_.has_value(), "Quiz did not frame its revealed place");
            const auto& target = layer().places[round_.target()].focus;
            const auto location = target.center();
            advanceCamera(camera_->started + 260);
            expect(std::abs(std::remainder(center_.x - location.x, 360.f)) < .01f &&
                std::abs(center_.y - location.y) < .01f, "Quiz camera stopped away from its target");
            expect(viewWidth_ >= target.width() * 2.25f && viewHeight_ >= target.height() * 2.25f,
                "Quiz zoom lost the surroundings of the highlighted place");
        };
        for (Mode mode : {Mode::locate, Mode::capitals, Mode::flags}) {
            setMode(mode);
            expect(!shown(randomBox_), "Quiz mode shows the random learning button");
            expect(round_.total() == 10, "Missing quiz questions");
            if (mode == Mode::flags) expect(flagFor(layer().places[round_.target()].flag) != nullptr, "Flag quiz image failed");
            for (std::size_t n = 0; n < 10; ++n) {
                const auto target = round_.target();
                if (mode == Mode::capitals) cameraAtTarget();
                else expect(!camera_ && viewWidth_ > 360.f, "Location was revealed before an answer");
                if (mode != Mode::locate) {
                    expect(std::find(round_.options().begin(), round_.options().end(), target) != round_.options().end(),
                        "Answer options omit the target");
                }
                answer(target);
                expect(round_.picked() == target && answerColor(target) == AnswerColor::correct,
                    "Correct answer feedback was not retained");
                cameraAtTarget();
                advance();
            }
            expect(round_.done() && round_.score() == 10, "Quiz score or completion failed");
        }
        setMode(Mode::learn);
        chooseScope(ScopeKind::countries);
        expect(!shown(divisionBox_), "Division picker showed before a country was selected");
        auto pickCountry = [&](const wchar_t* name) {
            openPicker(Picker::place);
            expect(SendMessageW(picker_, LB_GETCOUNT, 0, 0) >= 245, "Country list is incomplete");
            const auto row = SendMessageW(picker_, LB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(name));
            expect(row != LB_ERR, "Country missing from the country selector");
            acceptPicker(static_cast<std::size_t>(row));
            expect(selected_ && layer().places[*selected_].name == name && shown(divisionBox_),
                "Country selection did not show its profile");
        };
        auto learnText = [&] {
            const int length = GetWindowTextLengthW(profile_);
            std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
            text.resize(GetWindowTextW(profile_, text.data(), length + 1));
            return text;
        };
        pickCountry(L"Greenland");
        expect(shown(profile_) && layer().places[*selected_].authored && !layer().places[*selected_].quiz &&
            learnText().find(L"CIA World Factbook archive") != std::wstring::npos,
            "Archived territory profile did not appear in Learn");
        pickCountry(L"Baykonur Cosmodrome");
        expect(learnText().find(L"Sputnik") != std::wstring::npos, "Contextual Factbook card did not appear in Learn");
        pickCountry(L"Bir Tawil");
        expect(!layer().places[*selected_].authored && learnText().find(L"Map classification") != std::wstring::npos,
            "Map reference did not appear for a place without a Factbook card");
        pickCountry(L"Monaco");
        expect(!IsWindowEnabled(divisionBox_), "Whole-country placeholder appeared as a division");
        const auto beforeRandom = country_;
        clicked(idRandom, BN_CLICKED);
        expect(country_ && country_ != beforeRandom && selected_ == country_ && !layer().regional,
            "Random country did not update the country dropdown");
        RECT client{};
        GetClientRect(hwnd_, &client);
        layout(884, client.bottom);
        RECT baseline{};
        GetWindowRect(modeBox_, &baseline);
        LONG previousRight = baseline.right;
        for (HWND control : {scopeBox_, scopePlaceBox_, divisionBox_}) {
            RECT position{};
            GetWindowRect(control, &position);
            expect(position.top == baseline.top && position.left > previousRight &&
                position.right < baseline.left + 884 - 18, "Dropdowns do not fit in one row");
            previousRight = position.right;
        }
        layout(client.right, client.bottom);
        for (const auto& [country, division, total, centres] : {
                std::tuple{L"Japan", L"Tokyo", 47, 47}, std::tuple{L"United States of America", L"California", 51, 51},
                std::tuple{L"Brazil", L"São Paulo", 27, 27}, std::tuple{L"South Africa", L"Gauteng", 9, 9},
                std::tuple{L"Canada", L"Ontario", 13, 13}, std::tuple{L"Fiji", L"Rotuma", 5, 0},
                std::tuple{L"Kenya", L"Mombasa", 47, 47}, std::tuple{L"Mexico", L"Ciudad de México", 32, 32},
                std::tuple{L"Argentina", L"Río Negro", 24, 24}, std::tuple{L"Australia", L"Jervis Bay Territory", 10, 9},
                std::tuple{L"Colombia", L"Cundinamarca", 33, 33}, std::tuple{L"Nigeria", L"Lagos", 37, 37},
                std::tuple{L"Sweden", L"Blekinge", 21, 21}, std::tuple{L"Türkiye", L"Hatay", 81, 81}}) {
            pickCountry(country);
            expect(IsWindowEnabled(divisionBox_), "Country division picker was disabled");
            openPicker(Picker::division);
            expect(SendMessageW(picker_, LB_GETCOUNT, 0, 0) == total + 2, "Division list is incomplete");
            acceptPicker(1);
            expect(layer().regional && visible_.size() == static_cast<std::size_t>(total),
                "All divisions did not display the country's regions");
            if (std::wstring_view(country) == L"Fiji") {
                expect(scope_.extent.width() < 20 && std::abs(center_.x) > 170,
                    "Fiji's divisions were split by the antimeridian");
            }
            const auto& places = layer().places;
            const auto pinInExpectedPlace = [&](const Place& place, Point point) {
                if (place.country == L"Colombia" && place.name == L"Cundinamarca") {
                    return !place.contains(point) && std::any_of(places.begin(), places.end(), [&](const Place& host) {
                        return host.name == L"Bogota" && host.contains(point);
                    });
                }
                return place.contains(point);
            };
            const auto mappedCentres = std::count_if(places.begin(), places.end(), [&](const Place& place) {
                return !place.capital.empty() && place.hasPin() && pinInExpectedPlace(place, place.capitalPosition);
            });
            expect(mappedCentres == centres, "A verified administrative centre is missing or outside its division");
            openPicker(Picker::division);
            const auto row = SendMessageW(picker_, LB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(division));
            expect(row != LB_ERR, "Division missing from the selector");
            acceptPicker(static_cast<std::size_t>(row));
            expect(layer().regional && visible_.size() == 1 && selected_ &&
                layer().places[*selected_].name == division && layer().places[*selected_].country == country,
                "Division selection did not show its profile");
            const auto& focus = layer().places[*selected_].focus;
            expect(viewWidth_ >= focus.width() * 2.25f && viewHeight_ >= focus.height() * 2.25f,
                "Selecting a division cropped out its surroundings");
            if (std::wstring_view(country) == L"Canada")
                expect(learnText().find(L"Hudson Bay") != std::wstring::npos, "Division card did not load its blurb");
            if (std::wstring_view(country) == L"Colombia")
                expect(learnText().find(L"Bogota (separate division)") != std::wstring::npos,
                    "Cundinamarca's card does not explain its external centre");
            if (std::wstring_view(country) == L"Kenya")
                expect(layer().places[*selected_].contains({39.6682f, -4.0435f}),
                    "Mombasa's city centre is outside the county polygon");
            if (std::wstring_view(country) == L"Japan") {
                expect(layer().places[*selected_].capital == L"Shinjuku", "Tokyo's metropolitan seat is incorrect");
                const auto nearby = toPixels({140.12f, 35.61f}); // Chiba.
                expect(PtInRect(&map_, {std::lround(nearby.X), std::lround(nearby.Y)}),
                    "Tokyo's map lost nearby prefecture context");
            }
            if (centres > 0) {
                expect(shown(capitalLocation_), "Learn did not offer a way to zoom to the centre");
                clicked(idCapitalLocation, BN_CLICKED);
                expect(camera_ && pinInExpectedPlace(layer().places[*selected_], camera_->to),
                    "Zoom to centre did not target the administrative centre pin");
                expect(camera_->toWidth >= focus.width() * 2.25f && camera_->toHeight >= focus.height() * 2.25f,
                    "Zooming to the capital lost the division's surroundings");
                setMode(Mode::capitals);
                expect(round_.total() == 1 && round_.options().size() == 4 && !shown(capitalLocation_),
                    "A verified division could not be used in the capital quiz");
            }
            setMode(Mode::locate);
            expect(round_.total() == 1, "Individual division could not be used in the location quiz");
            setMode(Mode::learn);
        }
        pickCountry(L"France");
        expect(selected_ && layer().places[*selected_].name == L"France" && IsWindowEnabled(divisionBox_),
            "Country selection did not show its profile or divisions");
        openPicker(Picker::division);
        expect(SendMessageW(picker_, LB_GETCOUNT, 0, 0) == 15, "France division list is incomplete");
        const auto normandy = SendMessageW(picker_, LB_FINDSTRINGEXACT, -1, reinterpret_cast<LPARAM>(L"Normandy"));
        expect(normandy != LB_ERR, "Normandy is missing from the division selector");
        acceptPicker(static_cast<std::size_t>(normandy));
        expect(layer().regional && visible_.size() == 1 && selected_ &&
            layer().places[*selected_].name == L"Normandy", "Division selection did not show its profile");
        setMode(Mode::capitals);
        expect(!round_.done() && round_.total() == 1 && round_.options().size() == 4,
            "Scoped capital quiz lacks a question or distractors");
        expect(layer().places[round_.target()].flag.empty(), "Unexpected region flag");
        const auto correct = round_.target();
        const auto incorrect = *std::find_if(round_.options().begin(), round_.options().end(),
            [correct](auto option) { return option != correct; });
        answer(incorrect);
        expect(round_.picked() == incorrect && answerColor(incorrect) == AnswerColor::wrong &&
            answerColor(correct) == AnswerColor::correct, "Incorrect answer or correct option has the wrong treatment");
        answer(correct);
        expect(round_.picked() == incorrect && round_.score() == 0, "An answered question accepted another choice");
        advance();
        expect(round_.done() && !round_.picked(), "Pressed state survived advancing a question");
        openPicker(Picker::division);
        acceptPicker(1);
        expect(layer().regional && visible_.size() == 13 && round_.total() == 10, "All divisions did not start a regional round");
        openPicker(Picker::division);
        acceptPicker(0);
        expect(!layer().regional && visible_.size() == 1, "Whole country did not return to the country map");
        DestroyWindow(hwnd_);
        return 0;
    }

    int snapshot(const fs::path& output, bool feedback = false) {
        if (feedback) {
            chooseScope(ScopeKind::countries);
            const auto& countries = atlas_.layers.front().places;
            const auto france = std::find_if(countries.begin(), countries.end(), [](const Place& p) { return p.name == L"France"; });
            if (france == countries.end()) throw std::runtime_error("Feedback preview requires France.");
            chooseCountry(static_cast<std::size_t>(france - countries.begin()));
            chooseDivision(std::nullopt);
            setMode(Mode::capitals);
            const auto target = round_.target();
            const auto wrong = std::find_if(round_.options().begin(), round_.options().end(),
                [target](auto choice) { return choice != target; });
            if (wrong == round_.options().end()) throw std::runtime_error("Feedback preview requires a distractor.");
            answer(*wrong);
            if (camera_) advanceCamera(camera_->started + 260);
        }
        RECT bounds{};
        GetClientRect(hwnd_, &bounds);
        auto dc = GetDC(hwnd_);
        auto memory = CreateCompatibleDC(dc);
        auto bitmap = CreateCompatibleBitmap(dc, bounds.right, bounds.bottom);
        const auto old = SelectObject(memory, bitmap);
        paint(memory);
        EnumChildWindows(hwnd_, [](HWND child, LPARAM value) -> BOOL {
            if (!(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) return TRUE;
            const auto dc = reinterpret_cast<HDC>(value);
            RECT r{};
            GetWindowRect(child, &r);
            POINT origin{r.left, r.top};
            ScreenToClient(GetParent(child), &origin);
            const int saved = SaveDC(dc);
            SetViewportOrgEx(dc, origin.x, origin.y, nullptr);
            IntersectClipRect(dc, 0, 0, r.right - r.left, r.bottom - r.top);
            SendMessageW(child, WM_PRINT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_NONCLIENT | PRF_CHILDREN);
            RestoreDC(dc, saved);
            return TRUE;
        }, reinterpret_cast<LPARAM>(memory));
        SelectObject(memory, old);
        Bitmap picture(bitmap, nullptr);
        const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        const auto status = picture.Save(output.c_str(), &png, nullptr);
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(hwnd_, dc);
        DestroyWindow(hwnd_);
        return status == Ok ? 0 : 1;
    }

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* app = reinterpret_cast<Desktop*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            app = static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            app->hwnd_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        return app ? app->message(message, w, l) : DefWindowProcW(window, message, w, l);
    }

    static LRESULT CALLBACK searchProcedure(HWND control, UINT message, WPARAM key, LPARAM l,
                                            UINT_PTR, DWORD_PTR context) {
        auto* app = reinterpret_cast<Desktop*>(context);
        if (message == WM_KEYDOWN && key == VK_RETURN) {
            app->acceptSearch(0);
            return 0;
        }
        if (message == WM_KEYDOWN && key == VK_ESCAPE) {
            SetWindowTextW(control, L"");
            return 0;
        }
        return DefSubclassProc(control, message, key, l);
    }

    static LRESULT CALLBACK pickerProcedure(HWND control, UINT message, WPARAM key, LPARAM l,
                                            UINT_PTR, DWORD_PTR context) {
        auto* app = reinterpret_cast<Desktop*>(context);
        if (message == WM_KEYDOWN && key == VK_RETURN) {
            const auto row = SendMessageW(control, LB_GETCURSEL, 0, 0);
            if (row != LB_ERR) app->acceptPicker(static_cast<std::size_t>(row));
            return 0;
        }
        if (message == WM_KEYDOWN && key == VK_ESCAPE) {
            SetFocus(app->pickerKind_ == Picker::place ? app->scopePlaceBox_ : app->divisionBox_);
            return 0;
        }
        if (message == WM_LBUTTONUP) {
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            const auto hit = SendMessageW(control, LB_ITEMFROMPOINT, 0, l);
            RECT row{};
            if (!HIWORD(hit) && SendMessageW(control, LB_GETITEMRECT, LOWORD(hit),
                    reinterpret_cast<LPARAM>(&row)) != LB_ERR && PtInRect(&row, point)) {
                const auto handled = DefSubclassProc(control, message, key, l);
                app->acceptPicker(LOWORD(hit));
                return handled;
            }
        }
        if (message == WM_KILLFOCUS) ShowWindow(control, SW_HIDE);
        return DefSubclassProc(control, message, key, l);
    }

    HWND control(const wchar_t* kind, const wchar_t* value, DWORD style, int id, DWORD extended = 0) const {
        HWND child = CreateWindowExW(extended, kind, value, WS_CHILD | WS_TABSTOP | style,
            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return child;
    }

    void initialize() {
        font_ = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        inputBrush_ = CreateSolidBrush(rgb(Color(34, 52, 66)));
        modeBox_ = control(WC_BUTTONW, modeLabels[0], WS_VISIBLE | BS_OWNERDRAW, idMode);
        scopeBox_ = control(WC_BUTTONW, L"World", WS_VISIBLE | BS_OWNERDRAW, idScope);
        scopePlaceBox_ = control(WC_BUTTONW, L"", BS_OWNERDRAW, idScopePlace);
        divisionBox_ = control(WC_BUTTONW, L"", BS_OWNERDRAW, idDivision);
        randomBox_ = control(WC_BUTTONW, L"Random country", WS_VISIBLE | BS_OWNERDRAW, idRandom);
        search_ = control(WC_EDITW, L"", ES_AUTOHSCROLL | WS_VISIBLE, idSearch, WS_EX_CLIENTEDGE);
        SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Name or capital"));
        SetWindowSubclass(search_, searchProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
        results_ = control(WC_LISTBOXW, L"", LBS_NOTIFY | WS_VSCROLL | WS_BORDER, idResults);
        picker_ = control(WC_LISTBOXW, L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER, idPicker);
        SetWindowSubclass(picker_, pickerProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
        profile_ = control(MSFTEDIT_CLASS, L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 0);
        SendMessageW(profile_, EM_SETBKGNDCOLOR, 0, rgb(panel));
        CHARFORMAT2W format{};
        format.cbSize = sizeof(format);
        format.dwMask = CFM_COLOR | CFM_SIZE | CFM_FACE;
        format.crTextColor = rgb(ink);
        format.yHeight = 220;
        lstrcpynW(format.szFaceName, L"Segoe UI", LF_FACESIZE);
        SendMessageW(profile_, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&format));
        next_ = control(WC_BUTTONW, L"Start", BS_OWNERDRAW, idNext);
        for (int i = 0; i < 4; ++i) choices_[i] = control(WC_BUTTONW, L"", BS_OWNERDRAW, idChoice + i);
        controls_[0] = control(WC_BUTTONW, L"−", BS_OWNERDRAW | WS_VISIBLE, idZoomOut);
        controls_[1] = control(WC_BUTTONW, L"+", BS_OWNERDRAW | WS_VISIBLE, idZoomIn);
        controls_[2] = control(WC_BUTTONW, L"Fit map", BS_OWNERDRAW | WS_VISIBLE, idFit);
        controls_[3] = control(WC_BUTTONW, L"Zoom to place", BS_OWNERDRAW, idPlace);
        capitalLocation_ = control(WC_BUTTONW, L"Zoom to capital", BS_OWNERDRAW, idCapitalLocation);
        creditsBox_ = control(WC_BUTTONW, L"Map credits", BS_OWNERDRAW | WS_VISIBLE, idCredits);
        chooseScope(ScopeKind::world);
        const auto japan = std::find_if(layer().places.begin(), layer().places.end(),
            [](const Place& place) { return place.name == L"Japan"; });
        if (japan != layer().places.end()) select(static_cast<std::size_t>(japan - layer().places.begin()));
    }

    const Layer& layer() const { return atlas_.layers[scope_.layer]; }
    RectF mapArea() const { return rectangle(map_); }

    void layout(int width, int height) {
        if (!scopeBox_) return;
        const int panelWidth = std::clamp(width / 3, 310, 465);
        map_ = {18, mapTop, width - panelWidth - 30, height - 42};
        panel_ = {width - panelWidth - 16, mapTop, width - 18, height - 42};
        const int side = panel_.left + 20;
        const int contentWidth = panel_.right - side - 20;
        int x = 18;
        const std::array selectors{modeBox_, scopeBox_, scopePlaceBox_, divisionBox_};
        for (std::size_t i = 0; i < selectors.size(); ++i) {
            MoveWindow(selectors[i], x, selectorTop, selectorWidths[i], 27, TRUE);
            x += selectorWidths[i] + 12;
        }
        MoveWindow(randomBox_, width - 394, 28, 134, 27, TRUE);
        MoveWindow(search_, width - 248, 28, 229, 27, TRUE);
        MoveWindow(results_, width - 248, 57, 229, 176, TRUE);
        MoveWindow(profile_, side, panel_.top + 180, contentWidth,
            std::max(70, static_cast<int>(panel_.bottom - panel_.top - 242)), TRUE);
        MoveWindow(next_, side, panel_.bottom - 53, contentWidth, 34, TRUE);
        const int firstAnswer = panel_.top + 220;
        const int answerStep = std::clamp((static_cast<int>(panel_.bottom) - 116 - firstAnswer) / 4, 28, 44);
        for (int i = 0; i < 4; ++i)
            MoveWindow(choices_[i], side, firstAnswer + answerStep*i, contentWidth, answerStep - 6, TRUE);
        for (int i = 0; i < 2; ++i)
            MoveWindow(controls_[i], map_.right - 192 + i*44, map_.bottom - 47, 38, 33, TRUE);
        MoveWindow(controls_[2], map_.right - 104, map_.bottom - 47, 87, 33, TRUE);
        layoutProfileActions();
        MoveWindow(creditsBox_, width - 122, height - 34, 104, 25, TRUE);
        SetWindowPos(results_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (GetWindowLongPtrW(picker_, GWL_STYLE) & WS_VISIBLE) positionPicker();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void layoutProfileActions() {
        const bool showPlace = mode_ == Mode::learn && selected_.has_value();
        const bool showCapital = showPlace && layer().places[*selected_].hasPin()
            && !layer().places[*selected_].capital.empty();
        ShowWindow(controls_[3], showPlace ? SW_SHOW : SW_HIDE);
        ShowWindow(capitalLocation_, showCapital ? SW_SHOW : SW_HIDE);
        const int width = panel_.right - panel_.left - 40;
        if (width <= 0) return;
        const int left = panel_.left + 20, top = panel_.bottom - 53;
        const int placeWidth = showCapital ? (width - 8) / 2 : width;
        MoveWindow(controls_[3], left, top, placeWidth, 34, TRUE);
        if (showCapital) {
            SetWindowTextW(capitalLocation_, layer().regional ? L"Zoom to centre" : L"Zoom to capital");
            MoveWindow(capitalLocation_, left + placeWidth + 8, top, width - placeWidth - 8, 34, TRUE);
        }
    }

    void buildMapPaths() {
        fills_.clear();
        for (const auto& place : layer().places) {
            auto path = std::make_unique<GraphicsPath>(FillModeAlternate);
            for (const auto& ring : place.rings) append(*path, ring, true);
            fills_.push_back(std::move(path));
        }
        std::vector<PointF> points;
        std::vector<BYTE> types;
        for (const auto& arc : layer().arcs) {
            for (std::size_t i = 0; i < arc.size(); ++i) {
                points.emplace_back(arc[i].x, arc[i].y);
                types.push_back(i == 0 ? PathPointTypeStart : PathPointTypeLine);
            }
        }
        borders_ = std::make_unique<GraphicsPath>(points.data(), types.data(), static_cast<int>(points.size()));
    }

    void activateScope(Scope scope) {
        const bool rebuild = !borders_ || scope_.layer != scope.layer;
        scope_ = std::move(scope);
        if (rebuild) buildMapPaths();
        visible_.clear();
        inScope_.assign(layer().places.size(), false);
        for (std::size_t i = 0; i < layer().places.size(); ++i) {
            if (scope_.place && i != *scope_.place) continue;
            if (scope_.continent && layer().places[i].continent != scope_.label) continue;
            visible_.push_back(i);
            inScope_[i] = true;
        }
        fit(scope_.extent);
        selected_ = scope_.place;
        if (scope_.continent && visible_.size() == 1) selected_ = visible_.front();
        hovered_.reset();
        SetWindowTextW(search_, L"");
        updateScopeControls();
        if (mode_ == Mode::learn) updatePanel();
        else {
            startRound();
            SetFocus(hwnd_);
        }
    }

    void chooseScope(ScopeKind kind) {
        scopeKind_ = kind;
        continent_.reset();
        country_.reset();
        divisionsLayer_.reset();
        activateScope({});
    }

    void chooseContinent(std::size_t index) {
        continent_ = index;
        const auto& continent = continents[index];
        activateScope({continent.name, continent.extent, 0, std::nullopt, true});
    }

    void chooseCountry(std::size_t index) {
        country_ = index;
        divisionsLayer_.reset();
        const Place& country = atlas_.layers.front().places[index];
        for (std::size_t i = 1; i < atlas_.layers.size(); ++i) {
            const auto& candidate = atlas_.layers[i];
            if (candidate.regional && !candidate.places.empty() && candidate.places.front().country == country.name) {
                divisionsLayer_ = i;
                break;
            }
        }
        activateScope({country.name, placeFrame(country), 0, index});
    }

    void chooseDivision(std::optional<std::size_t> index) {
        const auto& divisions = atlas_.layers[*divisionsLayer_];
        if (index) {
            const auto& region = divisions.places[*index];
            activateScope({region.name, placeFrame(region), *divisionsLayer_, index});
        } else {
            Bounds bounds;
            const float center = atlas_.layers.front().places[*country_].focus.center().x;
            for (const auto& place : divisions.places) {
                for (const auto& ring : place.rings) {
                    for (const auto point : ring) {
                        bounds.include({center + std::remainder(point.x - center, 360.f), point.y});
                    }
                }
            }
            activateScope({divisions.places.front().country + L" · divisions", bounds, *divisionsLayer_, std::nullopt});
        }
    }

    void updateScopeControls() {
        SetWindowTextW(scopeBox_, scopeLabels[static_cast<std::size_t>(scopeKind_)]);
        ShowWindow(scopePlaceBox_, scopeKind_ == ScopeKind::world ? SW_HIDE : SW_SHOW);
        const auto& countries = atlas_.layers.front().places;
        if (scopeKind_ == ScopeKind::continents)
            SetWindowTextW(scopePlaceBox_, continent_ ? continents[*continent_].name : L"Choose continent");
        if (scopeKind_ == ScopeKind::countries)
            SetWindowTextW(scopePlaceBox_, country_ ? countries[*country_].name.c_str() : L"Choose country");
        ShowWindow(divisionBox_, country_ ? SW_SHOW : SW_HIDE);
        EnableWindow(divisionBox_, divisionsLayer_.has_value());
        const auto division = layer().regional
            ? (scope_.place ? layer().places[*scope_.place].name.c_str() : L"All divisions")
            : (divisionsLayer_ ? L"Whole country" : L"No divisions loaded");
        SetWindowTextW(divisionBox_, division);
    }

    void positionPicker() {
        RECT button{};
        GetWindowRect(pickerKind_ == Picker::place ? scopePlaceBox_ : divisionBox_, &button);
        POINT anchor{button.left, button.bottom + 2};
        ScreenToClient(hwnd_, &anchor);
        const auto rows = std::min<LRESULT>(10, SendMessageW(picker_, LB_GETCOUNT, 0, 0));
        const auto rowHeight = SendMessageW(picker_, LB_GETITEMHEIGHT, 0, 0);
        SetWindowPos(picker_, HWND_TOP, anchor.x, anchor.y, button.right - button.left,
            static_cast<int>(rows * rowHeight) + 3, SWP_NOACTIVATE);
    }

    void openPicker(Picker kind) {
        if (kind == Picker::division && !divisionsLayer_) return;
        const auto& places = atlas_.layers[kind == Picker::place ? 0 : *divisionsLayer_].places;
        SetWindowTextW(search_, L"");
        pickerKind_ = kind;
        pickerIds_.clear();
        SendMessageW(picker_, LB_RESETCONTENT, 0, 0);
        std::size_t selectedRow = 0;
        auto add = [&](const wchar_t* label) {
            SendMessageW(picker_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        };
        if (kind == Picker::place && scopeKind_ == ScopeKind::continents) {
            for (const auto& continent : continents) add(continent.name);
            selectedRow = continent_.value_or(0);
        } else {
            const auto current = kind == Picker::place ? country_ : (layer().regional ? scope_.place : std::nullopt);
            std::size_t offset = 0;
            if (kind == Picker::division) {
                add(L"Whole country");
                add(L"All divisions");
                offset = 2;
                selectedRow = layer().regional ? 1 : 0;
            }
            pickerIds_.resize(places.size());
            std::iota(pickerIds_.begin(), pickerIds_.end(), 0);
            std::sort(pickerIds_.begin(), pickerIds_.end(), [&](auto a, auto b) { return places[a].name < places[b].name; });
            for (std::size_t row = 0; row < pickerIds_.size(); ++row) {
                const auto index = pickerIds_[row];
                add(places[index].name.c_str());
                if (current == index) selectedRow = row + offset;
            }
        }
        SendMessageW(picker_, LB_SETCURSEL, selectedRow, 0);
        positionPicker();
        ShowWindow(picker_, SW_SHOW);
        SetFocus(picker_);
    }

    void acceptPicker(std::size_t row) {
        SetFocus(pickerKind_ == Picker::place ? scopePlaceBox_ : divisionBox_);
        ShowWindow(picker_, SW_HIDE);
        if (pickerKind_ == Picker::place) {
            if (scopeKind_ == ScopeKind::continents && row < continents.size()) chooseContinent(row);
            if (scopeKind_ == ScopeKind::countries && row < pickerIds_.size()) chooseCountry(pickerIds_[row]);
        } else if (row == 0) {
            chooseCountry(*country_);
        } else if (row == 1) {
            chooseDivision(std::nullopt);
        } else if (row - 2 < pickerIds_.size()) {
            chooseDivision(pickerIds_[row - 2]);
        }
    }

    void setMode(Mode mode) {
        mode_ = mode;
        SetWindowTextW(modeBox_, modeLabels[static_cast<std::size_t>(mode)]);
        ShowWindow(search_, mode_ == Mode::learn ? SW_SHOW : SW_HIDE);
        ShowWindow(randomBox_, mode_ == Mode::learn ? SW_SHOW : SW_HIDE);
        ShowWindow(results_, SW_HIDE);
        if (mode_ == Mode::learn) {
            if (!selected_ && scope_.place) selected_ = scope_.place;
            updatePanel();
        } else {
            startRound();
            SetFocus(hwnd_);
        }
    }

    void startRound() {
        selected_.reset();
        round_.start(layer(), visible_, mode_);
        feedback_.clear();
        fit(scope_.extent);
        frameQuestion();
        updatePanel();
    }

    void select(std::size_t index) {
        selected_ = index;
        updatePanel();
    }

    void randomCountry() {
        if (mode_ != Mode::learn) return;
        const auto& countries = atlas_.layers.front().places;
        const auto current = scopeKind_ == ScopeKind::countries ? country_ : selected_;
        std::vector<std::size_t> candidates;
        for (std::size_t i = 0; i < countries.size(); ++i) {
            if (current != i && countries[i].authored && countries[i].name != L"Antarctica" &&
                (!scope_.continent || inScope_[i])) {
                candidates.push_back(i);
            }
        }
        if (candidates.empty()) return;
        const auto draw = std::uniform_int_distribution<std::size_t>(0, candidates.size() - 1)(random_);
        const auto country = candidates[draw];
        if (scopeKind_ == ScopeKind::countries) {
            chooseCountry(country);
        } else {
            SetWindowTextW(search_, L"");
            select(country);
            fit(placeFrame(countries[country]));
        }
    }

    void answer(std::size_t index) {
        if (mode_ == Mode::learn || round_.done() || round_.answered()) return;
        const auto& place = layer().places[round_.target()];
        const bool correct = round_.answer(index);
        const std::wstring label = mode_ == Mode::capitals ? place.capital : place.name;
        feedback_ = (correct ? L"Correct. " : L"Correct answer: ") + label;
        selected_ = round_.target();
        focusCamera(placeFrame(place));
        updatePanel();
        SetFocus(hwnd_);
    }

    void advance() {
        if (round_.done()) {
            startRound();
        } else if (round_.answered()) {
            round_.next();
            selected_.reset();
            feedback_.clear();
            frameQuestion();
            updatePanel();
        }
        SetFocus(hwnd_);
    }

    void frameQuestion() {
        if (round_.done()) return;
        if (mode_ == Mode::capitals) focusCamera(placeFrame(layer().places[round_.target()]));
        else fit(scope_.extent);
    }

    AnswerColor answerColor(std::size_t index) const {
        if (mode_ == Mode::learn || round_.done() || !round_.answered()) return AnswerColor::neutral;
        if (index == round_.target()) return AnswerColor::correct;
        return round_.picked() == index ? AnswerColor::wrong : AnswerColor::neutral;
    }

    void updatePanel() {
        const bool learn = mode_ == Mode::learn;
        EnableWindow(randomBox_, !scope_.continent || scope_.label != L"Antarctica");
        ShowWindow(profile_, learn && selected_ ? SW_SHOW : SW_HIDE);
        layoutProfileActions();
        if (learn && selected_) {
            const auto& place = layer().places[*selected_];
            std::wstring body = place.summary;
            if (!body.empty() && !place.description.empty()) body += L"\n\n";
            body += place.description;
            SetWindowTextW(profile_, body.c_str());
            CHARFORMAT2W heading{};
            heading.cbSize = sizeof(heading);
            heading.dwMask = CFM_BOLD | CFM_COLOR;
            heading.dwEffects = CFE_BOLD;
            heading.crTextColor = rgb(accent);
            std::size_t start = body.size() - place.description.size();
            while (start < body.size()) {
                const auto titleEnd = body.find(L'\n', start);
                const auto next = body.find(L"\n\n", start);
                if (titleEnd != std::wstring::npos && titleEnd != next) {
                    SendMessageW(profile_, EM_SETSEL, start, titleEnd);
                    SendMessageW(profile_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&heading));
                }
                if (next == std::wstring::npos) break;
                start = next + 2;
            }
            SendMessageW(profile_, EM_SETSEL, 0, 0);
            SendMessageW(profile_, EM_SCROLLCARET, 0, 0);
        }
        for (std::size_t i = 0; i < choices_.size(); ++i) {
            const bool active = !learn && !round_.done() && i < round_.options().size();
            ShowWindow(choices_[i], active ? SW_SHOW : SW_HIDE);
            if (active) {
                const auto index = round_.options()[i];
                const auto& p = layer().places[index];
                const auto color = answerColor(index);
                const wchar_t* mark = color == AnswerColor::correct ? L"  ✓  " : (color == AnswerColor::wrong ? L"  ×  " : L"  ");
                const std::wstring label = std::to_wstring(i + 1) + mark + (mode_ == Mode::capitals ? p.capital : p.name);
                SetWindowTextW(choices_[i], label.c_str());
                EnableWindow(choices_[i], !round_.answered());
                InvalidateRect(choices_[i], nullptr, FALSE);
            }
        }
        ShowWindow(next_, !learn && (round_.answered() || (round_.done() && round_.total())) ? SW_SHOW : SW_HIDE);
        SetWindowTextW(next_, round_.done() ? L"Play again" : L"Next question");
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void search() {
        const int length = GetWindowTextLengthW(search_);
        std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
        GetWindowTextW(search_, value.data(), length + 1);
        value.resize(length);
        resultsIds_.clear();
        SendMessageW(results_, LB_RESETCONTENT, 0, 0);
        if (!value.empty() && mode_ == Mode::learn) {
            for (const auto id : visible_) {
                const auto& place = layer().places[id];
                if (geography::matchesText(place.name, value) || geography::matchesText(place.capital, value)) {
                    resultsIds_.push_back(id);
                    SendMessageW(results_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(place.name.c_str()));
                    if (resultsIds_.size() >= 40) break;
                }
            }
        }
        ShowWindow(results_, resultsIds_.empty() ? SW_HIDE : SW_SHOW);
        if (!resultsIds_.empty()) SetWindowPos(results_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void acceptSearch(std::size_t index) {
        if (index >= resultsIds_.size()) return;
        const auto place = resultsIds_[index];
        SetWindowTextW(search_, L"");
        select(place);
        fit(placeFrame(layer().places[place]));
        SetFocus(hwnd_);
    }

    Bounds placeFrame(const Place& place, std::optional<Point> centre = std::nullopt) const {
        float minWidth = 10.f, minHeight = 6.f;
        if (!place.country.empty() && country_) {
            const auto& parent = atlas_.layers.front().places[*country_].focus;
            // Keep a useful stretch of the parent country around small divisions.
            minWidth = std::clamp(parent.width() * .36f, 2.8f, 14.f);
            minHeight = std::clamp(parent.height() * .36f, 1.8f, 10.f);
        }
        const Point location = centre.value_or(place.focus.center());
        const float halfWidth = std::max(place.focus.width() * 1.15f, minWidth / 2);
        const float halfHeight = std::max(place.focus.height() * 1.15f, minHeight / 2);
        return {location.x - halfWidth, location.y - halfHeight,
                location.x + halfWidth, location.y + halfHeight};
    }

    float scale() const {
        const auto r = mapArea();
        return std::min((r.Width - 42) / viewWidth_, (r.Height - 42) / viewHeight_);
    }

    void fit(const Bounds& bounds) {
        stopCamera();
        center_ = bounds.center();
        viewWidth_ = std::max(bounds.width() * 1.05f, 1.6f);
        viewHeight_ = std::max(bounds.height() * 1.07f, 1.0f);
        InvalidateRect(hwnd_, &map_, FALSE);
    }

    void stopCamera() {
        if (!camera_) return;
        KillTimer(hwnd_, idCamera);
        camera_.reset();
    }

    void focusCamera(const Bounds& bounds) {
        const auto target = bounds.center();
        const Point nearest{center_.x + std::remainder(target.x - center_.x, 360.f), target.y};
        camera_ = CameraMove{center_, nearest, viewWidth_, viewHeight_,
            std::max(bounds.width(), 1.6f), std::max(bounds.height(), 1.0f), GetTickCount64()};
        if (!SetTimer(hwnd_, idCamera, 16, nullptr)) advanceCamera(camera_->started + 260);
    }

    void advanceCamera(ULONGLONG now) {
        if (!camera_) return;
        const auto& move = *camera_;
        const float t = std::min(1.f, static_cast<float>(now - move.started) / 260.f);
        const float eased = t * t * (3.f - 2.f*t);
        center_ = {std::lerp(move.from.x, move.to.x, eased), std::lerp(move.from.y, move.to.y, eased)};
        viewWidth_ = std::lerp(move.fromWidth, move.toWidth, eased);
        viewHeight_ = std::lerp(move.fromHeight, move.toHeight, eased);
        if (t == 1.f) stopCamera();
        InvalidateRect(hwnd_, &map_, FALSE);
    }

    Point toGeo(POINT p) const {
        const auto r = mapArea();
        const auto s = scale();
        return {center_.x + (p.x - r.X - r.Width / 2) / s,
                center_.y - (p.y - r.Y - r.Height / 2) / s};
    }

    PointF toPixels(Point p) const {
        const auto r = mapArea();
        const auto s = scale();
        return {r.X + r.Width / 2 + std::remainder(p.x - center_.x, 360.f) * s,
                r.Y + r.Height / 2 - (p.y - center_.y) * s};
    }

    void zoom(float multiplier, POINT origin) {
        stopCamera();
        const auto before = toGeo(origin);
        viewWidth_ = std::clamp(viewWidth_ / multiplier, .35f, 700.f);
        viewHeight_ = std::clamp(viewHeight_ / multiplier, .21f, 360.f);
        const auto after = toGeo(origin);
        center_.x += before.x - after.x;
        center_.y += before.y - after.y;
        InvalidateRect(hwnd_, &map_, FALSE);
    }

    std::optional<std::size_t> pick(POINT pixel) const {
        if (!PtInRect(&map_, pixel)) return {};
        auto point = toGeo(pixel);
        point.x = std::remainder(point.x, 360.f);
        std::optional<std::size_t> small;
        float minimum = 8.f;
        for (const auto i : visible_) {
            const auto& place = layer().places[i];
            if (place.contains(point)) return i;
            if (std::max(place.focus.width(), place.focus.height()) * scale() < 12.f) {
                const auto position = toPixels(place.labelPosition());
                const float distance = std::hypot(position.X - pixel.x, position.Y - pixel.y);
                if (distance < minimum) {
                    minimum = distance;
                    small = i;
                }
            }
        }
        return small;
    }

    Image* flagFor(const std::wstring& code) {
        if (code.empty()) return nullptr;
        if (currentFlag_ != code) {
            currentFlag_ = code;
            const auto path = assetPath_ / L"flags" / (code + L".png");
            flag_.reset(Image::FromFile(path.c_str()));
            if (flag_ && flag_->GetLastStatus() != Ok) flag_.reset();
        }
        return flag_.get();
    }

    void drawFlag(Graphics& g, const std::wstring& code, RectF region) {
        Image* image = flagFor(code);
        if (!image) return;
        const auto iw = static_cast<float>(image->GetWidth());
        const auto ih = static_cast<float>(image->GetHeight());
        const auto ratio = std::min(region.Width / iw, region.Height / ih);
        RectF imageRect(region.X + (region.Width - iw * ratio) / 2, region.Y + (region.Height - ih * ratio) / 2,
            iw * ratio, ih * ratio);
        g.DrawImage(image, imageRect);
        Pen frame(line);
        g.DrawRectangle(&frame, imageRect);
    }

    void drawMap(Graphics& g) {
        const auto r = mapArea();
        fill(g, sea, r);
        if (r.Width < 60 || r.Height < 60) return;
        const auto saved = g.Save();
        g.SetClip(r);
        const float s = scale();
        const auto zero = toPixels({0, 0});
        // Use the unwrapped X origin for each copy of the world.
        const float worldX = r.X + r.Width / 2 - center_.x * s;
        const float low = center_.x - r.Width / (2 * s);
        const float high = center_.x + r.Width / (2 * s);
        Pen grid(Color(48, 118, 161, 181), .9f / s);
        const int spacing = s > 17 ? 5 : (s > 7 ? 15 : 30);
        SolidBrush primary(land), secondary(fadedLand), highlight(selectedLand), hover(Color(90, 155, 141));
        Pen strokes(Color(23, 58, 67), 1.05f / s);
        Pen outline(selectedEdge, 1.6f / s);
        const bool worldAtRest = scopeKind_ == ScopeKind::world && std::abs(center_.x) < .1f && viewWidth_ >= 360.f;
        const int firstCopy = worldAtRest ? 0 : static_cast<int>(std::floor((low + 180) / 360));
        const int lastCopy = worldAtRest ? 0 : static_cast<int>(std::floor((high + 180) / 360));
        for (int copy = firstCopy; copy <= lastCopy; ++copy) {
            const float shift = copy * 360.f;
            Matrix transform(s, 0, 0, -s, worldX + shift*s, zero.Y);
            g.SetTransform(&transform);
            for (int lon = -180; lon <= 180; lon += spacing)
                g.DrawLine(&grid, PointF(static_cast<float>(lon), -90), PointF(static_cast<float>(lon), 90));
            for (int lat = -90; lat <= 90; lat += spacing)
                g.DrawLine(&grid, PointF(-180, static_cast<float>(lat)), PointF(180, static_cast<float>(lat)));
            for (std::size_t i = 0; i < fills_.size(); ++i) {
                const auto& bounds = layer().places[i].bounds;
                if (bounds.right + shift >= low && bounds.left + shift <= high)
                    g.FillPath(inScope_[i] ? &primary : &secondary, fills_[i].get());
            }
            if (hovered_ && hovered_ != selected_ && !dragging_) g.FillPath(&hover, fills_[*hovered_].get());
            if (selected_) g.FillPath(&highlight, fills_[*selected_].get());
            g.DrawPath(&strokes, borders_.get());
            if (selected_) g.DrawPath(&outline, fills_[*selected_].get());
        }
        g.Restore(saved);
        if (selected_) {
            const auto& p = layer().places[*selected_];
            if (p.hasPin() || std::max(p.focus.width(), p.focus.height()) * s < 12) {
                const auto label = toPixels(p.labelPosition());
                POINT position{static_cast<LONG>(label.X), static_cast<LONG>(label.Y)};
                if (PtInRect(&map_, position)) {
                    SolidBrush dot(selectedEdge), edge(sea);
                    g.FillEllipse(&edge, label.X - 5, label.Y - 5, 10.f, 10.f);
                    g.FillEllipse(&dot, label.X - 3, label.Y - 3, 6.f, 6.f);
                }
            }
        }
        fill(g, Color(226, 18, 33, 45), {r.X + 13, r.Y + 12, 205, 34});
        print(g, scope_.label, {r.X + 23, r.Y + 18, 187, 24}, 15, ink, true);
        if (hovered_ && hovered_ != selected_ && !dragging_ && (mode_ == Mode::learn || round_.answered())) {
            fill(g, Color(222, 18, 33, 45), {r.X + 13, r.GetBottom() - 44, 238, 31});
            print(g, layer().places[*hovered_].name, {r.X + 22, r.GetBottom() - 40, 225, 25}, 15, ink);
        }
    }

    void drawPanel(Graphics& g) {
        const auto r = rectangle(panel_);
        fill(g, panel, r);
        const float x = r.X + 20, y = r.Y + 20, width = r.Width - 40;
        if (mode_ == Mode::learn) {
            if (!selected_) {
                print(g, scope_.continent ? scope_.label : L"Explore the map", {x, y + 8, width, 40}, 27, ink, true);
                const auto description = scope_.continent
                    ? std::to_wstring(visible_.size()) + L" places on this map. Select one to read its Factbook card."
                    : L"Select a place on the map or search by name to read its Factbook card.";
                print(g, description,
                    {x, y + 59, width, 80}, 17, muted, false, true);
                return;
            }
            const auto& p = layer().places[*selected_];
            const float textWidth = p.flag.empty() ? width : width - 96;
            print(g, p.country.empty() ? p.continent : p.country, {x, y, textWidth, 24}, 15, accent, true);
            print(g, p.name, {x, y + 28, textWidth, 69}, 28, ink, true, true);
            drawFlag(g, p.flag, {r.GetRight() - 107, y + 24, 86, 59});
            if (!p.capital.empty()) {
                print(g, (layer().regional ? L"Seat  " : L"Capital  ") + p.capital, {x, y + 104, width, 27}, 16, muted);
            }
            print(g, layer().regional ? L"Division profile" : (p.authored ? L"Factbook profile" : L"Map reference"),
                {x, y + 132, width, 23}, 15, accent, true);
            return;
        }
        const wchar_t* title = mode_ == Mode::locate ? L"Find on map" : (mode_ == Mode::capitals ? L"Capitals" : L"Flags");
        print(g, title, {x, y, width, 36}, 27, ink, true);
        if (round_.done()) {
            if (round_.total() == 0) {
                print(g, L"This scope has no eligible questions for this quiz. Choose another scope or mode.",
                    {x, y + 65, width, 95}, 17, muted, false, true);
            } else {
                print(g, L"Round complete", {x, y + 62, width, 42}, 27, accent, true);
                print(g, std::to_wstring(round_.score()) + L" / " + std::to_wstring(round_.total()) + L" correct",
                    {x, y + 117, width, 31}, 19, ink);
            }
            return;
        }
        print(g, L"Question " + std::to_wstring(round_.question()) + L" / " + std::to_wstring(round_.total())
            + L"      Score " + std::to_wstring(round_.score()), {x, y + 42, width, 24}, 15, muted);
        const Place& target = layer().places[round_.target()];
        const wchar_t* capitalPrompt = layer().regional ? L"What is the administrative centre of " : L"What is the capital of ";
        std::wstring prompt = mode_ == Mode::flags ? L"Which place uses this flag?"
            : (mode_ == Mode::capitals ? capitalPrompt + target.name + L"?" : L"Find " + target.name);
        print(g, prompt, {x, y + 72, width, mode_ == Mode::flags ? 44.f : 95.f}, 21, ink, true, true);
        if (mode_ == Mode::flags) drawFlag(g, target.flag, {x + 6, y + 114, width - 12, 83});
        if (round_.answered()) print(g, feedback_, {x, r.GetBottom() - 114, width, 46},
            17, round_.picked() == round_.target() ? good : bad, true, true);
    }

    void paint(HDC dc) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        if (client.right <= 0 || client.bottom <= 0) return;
        HDC buffer = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
        auto old = SelectObject(buffer, bitmap);
        {
            Graphics g(buffer);
            g.Clear(shell);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
            fill(g, header, {0, 0, static_cast<float>(client.right), mapTop - 7.f});
            print(g, L"Geography Challenge", {21, 20, 240, 31}, 20, ink, true);
            const std::array labels{
                L"Mode", L"Map scope",
                scopeKind_ == ScopeKind::world ? L"" : (scopeKind_ == ScopeKind::countries ? L"Country" : L"Continent"),
                country_ ? L"Administrative division" : L"",
            };
            float selectorX = 18;
            for (std::size_t i = 0; i < labels.size(); ++i) {
                print(g, labels[i], {selectorX, selectorTop - 20.f, static_cast<float>(selectorWidths[i]), 19}, 12, muted);
                selectorX += selectorWidths[i] + 12;
            }
            if (mode_ == Mode::learn) {
                const float x = static_cast<float>(client.right - 248);
                print(g, L"Search places", {x, 8, 229, 20}, 12, muted);
                fill(g, Color(34, 52, 66), {x, 28, 229, 27});
            }
            drawMap(g);
            drawPanel(g);
            const wchar_t* status = mode_ == Mode::learn
                ? L"Select a place to read its profile   ·   Drag to pan   ·   Wheel to zoom"
                : L"Drag to pan   ·   Wheel to zoom   ·   1–4 select an answer   ·   Enter continues";
            print(g, status, {20, static_cast<float>(client.bottom - 31), static_cast<float>(client.right - 154), 25},
                14, muted);
        }
        BitBlt(dc, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
        SelectObject(buffer, old);
        DeleteObject(bitmap);
        DeleteDC(buffer);
    }

    void drawButton(const DRAWITEMSTRUCT& item) {
        const auto box = rectangle(item.rcItem);
        Graphics g(item.hDC);
        const bool enabled = !(item.itemState & ODS_DISABLED);
        const auto row = static_cast<std::size_t>(item.CtlID - idChoice);
        const bool answer = item.CtlID >= idChoice && row < round_.options().size();
        const auto index = answer ? std::optional{round_.options()[row]} : std::nullopt;
        const bool heldAnswer = index && round_.picked() == index && mode_ != Mode::learn;
        const auto result = index ? answerColor(*index) : AnswerColor::neutral;
        const bool pressed = heldAnswer || (item.itemState & ODS_SELECTED);
        Color surface = pressed ? Color(56, 91, 99) : Color(39, 62, 77);
        Color rim = (item.itemState & ODS_FOCUS) ? accent : line;
        if (result == AnswerColor::correct) {
            surface = pressed ? Color(28, 89, 63) : Color(38, 113, 76);
            rim = good;
        } else if (result == AnswerColor::wrong) {
            surface = Color(126, 52, 49);
            rim = bad;
        }
        fill(g, surface, box);
        Pen edge(rim);
        g.DrawRectangle(&edge, box.X + .5f, box.Y + .5f, box.Width - 1, box.Height - 1);
        if (pressed) {
            fill(g, Color(125, 8, 16, 20), {box.X + 1, box.Y + 1, box.Width - 2, 3});
            fill(g, Color(125, 8, 16, 20), {box.X + 1, box.Y + 4, 2, box.Height - 5});
        }
        wchar_t title[512]{};
        GetWindowTextW(item.hwndItem, title, 512);
        Font font(L"Segoe UI", 15.f, FontStyleBold, UnitPixel);
        SolidBrush text(enabled || result != AnswerColor::neutral ? ink : muted);
        StringFormat format;
        const bool selector = item.CtlID == idScope || item.CtlID == idMode
            || item.CtlID == idScopePlace || item.CtlID == idDivision;
        format.SetAlignment(item.CtlID >= idChoice || selector ? StringAlignmentNear : StringAlignmentCenter);
        format.SetLineAlignment(StringAlignmentCenter);
        format.SetTrimming(StringTrimmingEllipsisWord);
        format.SetFormatFlags(StringFormatFlagsNoWrap);
        const float inset = pressed ? 2.f : 0.f;
        g.DrawString(title, -1, &font,
            {box.X + 11 + inset, box.Y + inset, box.Width - (selector ? 35 : 22), box.Height - inset}, &format, &text);
        if (selector) {
            const float right = box.GetRight() - 12, middle = box.Y + box.Height / 2;
            PointF arrow[]{{right - 8, middle - 2}, {right, middle - 2}, {right - 4, middle + 3}};
            g.FillPolygon(&text, arrow, 3);
        }
    }

    void openSelector(bool isScope) {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        const auto current = isScope ? static_cast<std::size_t>(scopeKind_) : static_cast<std::size_t>(mode_);
        const auto count = isScope ? scopeLabels.size() : modeLabels.size();
        for (std::size_t i = 0; i < count; ++i) {
            const auto label = isScope ? scopeLabels[i] : modeLabels[i];
            AppendMenuW(menu, MF_STRING | (i == current ? MF_CHECKED : 0), i + 1, label);
        }
        RECT button{};
        GetWindowRect(isScope ? scopeBox_ : modeBox_, &button);
        const auto selected = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, button.left, button.bottom, hwnd_, nullptr);
        DestroyMenu(menu);
        if (!selected) return;
        if (isScope) {
            const auto kind = static_cast<ScopeKind>(selected - 1);
            if (kind != scopeKind_) chooseScope(kind);
            if (kind != ScopeKind::world) openPicker(Picker::place);
        } else {
            setMode(static_cast<Mode>(selected - 1));
        }
    }

    void clicked(int id, int notification) {
        if (id == idScope || id == idMode) {
            openSelector(id == idScope);
        } else if (id == idScopePlace || id == idDivision) {
            openPicker(id == idScopePlace ? Picker::place : Picker::division);
        } else if (id == idRandom && notification == BN_CLICKED) {
            randomCountry();
        } else if (id == idCredits && notification == BN_CLICKED) {
            MessageBoxW(hwnd_,
                L"World and regional boundaries: Natural Earth · naturalearthdata.com\n\n"
                L"Monaco boundary and Karlskrona pin: © OpenStreetMap contributors, ODbL · openstreetmap.org/copyright\n\n"
                L"Vatican City and Kenya county boundaries: geoBoundaries · geoboundaries.org\n\n"
                L"Administrative centres: GeoNames, CC BY · geonames.org; Natural Earth; Wikidata\n\n"
                L"Country flags: Flagpedia · flagpedia.net",
                L"Geography Challenge Map Credits", MB_OK | MB_ICONINFORMATION);
        } else if (id == idSearch && notification == EN_CHANGE) {
            search();
        } else if (id == idResults && notification == LBN_SELCHANGE) {
            acceptSearch(static_cast<std::size_t>(SendMessageW(results_, LB_GETCURSEL, 0, 0)));
        } else if (id == idNext) {
            advance();
        } else if (id >= idChoice && id < idChoice + 4) {
            const auto i = static_cast<std::size_t>(id - idChoice);
            if (i < round_.options().size()) answer(round_.options()[i]);
        } else if (id == idFit) {
            fit(scope_.extent);
        } else if (id == idPlace && selected_) {
            focusCamera(placeFrame(layer().places[*selected_]));
        } else if (id == idCapitalLocation && selected_) {
            const auto& place = layer().places[*selected_];
            if (place.hasPin()) {
                focusCamera(placeFrame(place, place.capitalPosition));
            }
        } else if (id == idZoomIn || id == idZoomOut) {
            zoom(id == idZoomIn ? 1.35f : 1.f / 1.35f,
                POINT{(map_.left + map_.right) / 2, (map_.top + map_.bottom) / 2});
        }
    }

    LRESULT message(UINT message, WPARAM w, LPARAM l) {
        switch (message) {
        case WM_CREATE: initialize(); return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {900, 700};
            return 0;
        case WM_SIZE: layout(LOWORD(l), HIWORD(l)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT p{};
            paint(BeginPaint(hwnd_, &p));
            EndPaint(hwnd_, &p);
            return 0;
        }
        case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(w)); return 0;
        case WM_TIMER:
            if (w == idCamera) advanceCamera(GetTickCount64());
            return 0;
        case WM_COMMAND: clicked(LOWORD(w), HIWORD(w)); return 0;
        case WM_DRAWITEM: drawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(l)); return TRUE;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            SetTextColor(reinterpret_cast<HDC>(w), rgb(ink));
            SetBkColor(reinterpret_cast<HDC>(w), rgb(Color(34, 52, 66)));
            return reinterpret_cast<LRESULT>(inputBrush_);
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd_, &p);
            if (PtInRect(&map_, p)) zoom(std::pow(1.25f, GET_WHEEL_DELTA_WPARAM(w) / 120.f), p);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (PtInRect(&map_, p)) {
                SetFocus(hwnd_);
                SetWindowTextW(search_, L"");
                stopCamera();
                pointer_ = p;
                held_ = true;
                dragging_ = false;
                SetCapture(hwnd_);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (held_) {
                const LONG dx = p.x - pointer_.x, dy = p.y - pointer_.y;
                if (dragging_ || std::abs(dx) + std::abs(dy) > 4) {
                    dragging_ = true;
                    center_.x -= dx / scale();
                    center_.y += dy / scale();
                    pointer_ = p;
                    InvalidateRect(hwnd_, &map_, FALSE);
                }
            } else {
                auto hover = pick(p);
                if (hover != hovered_) {
                    hovered_ = hover;
                    InvalidateRect(hwnd_, &map_, FALSE);
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (held_) {
                held_ = false;
                ReleaseCapture();
                if (!dragging_) {
                    if (auto point = pick({GET_X_LPARAM(l), GET_Y_LPARAM(l)})) {
                        if (mode_ == Mode::learn) select(*point);
                        if (mode_ == Mode::locate) answer(*point);
                    }
                }
                dragging_ = false;
            }
            return 0;
        case WM_CAPTURECHANGED: held_ = false; return 0;
        case WM_KEYDOWN:
            if (mode_ != Mode::learn) {
                if (w >= '1' && w <= '4') clicked(idChoice + static_cast<int>(w - '1'), 0);
                if (w == VK_RETURN) advance();
            }
            return 0;
        case WM_DESTROY:
            stopCamera();
            DeleteObject(font_);
            DeleteObject(inputBrush_);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd_, message, w, l);
    }

    Atlas atlas_;
    fs::path assetPath_;
    Scope scope_;
    ScopeKind scopeKind_{ScopeKind::world};
    Picker pickerKind_{Picker::place};
    std::optional<std::size_t> continent_, country_, divisionsLayer_;
    Mode mode_{Mode::learn};
    geography::Round round_;
    std::vector<std::size_t> visible_, resultsIds_, pickerIds_;
    std::vector<bool> inScope_;
    std::vector<std::unique_ptr<GraphicsPath>> fills_;
    std::unique_ptr<GraphicsPath> borders_;
    std::optional<std::size_t> selected_, hovered_;
    std::wstring currentFlag_, feedback_;
    std::unique_ptr<Image> flag_;
    bool held_{}, dragging_{};
    POINT pointer_{};
    Point center_{};
    float viewWidth_{360}, viewHeight_{180};
    std::optional<CameraMove> camera_;
    RECT map_{0, 0, 800, 600}, panel_{};
    HWND hwnd_{}, modeBox_{}, scopeBox_{}, scopePlaceBox_{}, divisionBox_{}, picker_{};
    HWND search_{}, results_{}, profile_{}, next_{}, randomBox_{}, creditsBox_{}, capitalLocation_{};
    std::mt19937 random_{std::random_device{}()};
    std::array<HWND, 4> choices_{}, controls_{};
    HFONT font_{};
    HBRUSH inputBrush_{};
};

fs::path executableAssets() {
    std::wstring location(32768, L'\0');
    location.resize(GetModuleFileNameW(nullptr, location.data(), static_cast<DWORD>(location.size())));
    return fs::path(location).parent_path() / L"assets";
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    ULONG_PTR graphics{};
    GdiplusStartupInput startup;
    if (GdiplusStartup(&graphics, &startup, nullptr) != Ok) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    HMODULE richEdit = LoadLibraryW(L"Msftedit.dll");
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    const bool test = count > 1 && std::wstring(arguments[1]) == L"--self-test";
    const bool snapshot = count > 2 && std::wstring(arguments[1]) == L"--snapshot";
    int result = 1;
    try {
        if (!richEdit) throw std::runtime_error("Windows Rich Edit could not be initialized.");
        const auto assets = executableAssets();
        Desktop app(Atlas::load(assets / L"atlas.bin"), assets);
        if (!app.create(instance)) throw std::runtime_error("The desktop window could not be opened.");
        result = test ? app.selfTest() : (snapshot
            ? app.snapshot(arguments[2], count > 3 && std::wstring(arguments[3]) == L"feedback") : app.run(show));
    } catch (const std::exception& error) {
        if (test || snapshot) std::fprintf(stderr, "%s\n", error.what());
        else MessageBoxA(nullptr, error.what(), "Geography Challenge", MB_OK | MB_ICONERROR);
    }
    if (arguments) LocalFree(arguments);
    if (richEdit) FreeLibrary(richEdit);
    GdiplusShutdown(graphics);
    return result;
}
