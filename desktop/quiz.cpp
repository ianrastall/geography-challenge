#include "quiz.hpp"

#include <algorithm>
#include <numeric>
#include <unordered_set>

namespace geography {

void Round::start(const Layer& layer, const std::vector<std::size_t>& visible, Mode mode) {
    layer_ = &layer;
    mode_ = mode;
    eligible_.clear();
    current_ = score_ = 0;
    picked_.reset();
    for (const auto index : visible) {
        if (eligible(layer.places[index])) eligible_.push_back(index);
    }
    questions_ = eligible_;
    std::shuffle(questions_.begin(), questions_.end(), random_);
    if (questions_.size() > 10) questions_.resize(10);
    buildOptions();
}

bool Round::answer(std::size_t place) {
    if (done() || answered()) return false;
    picked_ = place;
    const bool correct = target() == place;
    if (correct) ++score_;
    return correct;
}

void Round::next() {
    if (!answered()) return;
    ++current_;
    picked_.reset();
    buildOptions();
}

bool Round::eligible(const Place& place) const {
    return place.quiz && (mode_ != Mode::capitals || !place.capital.empty())
        && (mode_ != Mode::flags || !place.flag.empty());
}

void Round::buildOptions() {
    options_.clear();
    if (done() || mode_ == Mode::locate) return;
    auto label = [this](std::size_t index) -> const std::wstring& {
        const auto& place = layer_->places[index];
        return mode_ == Mode::capitals ? place.capital : place.name;
    };
    const auto correct = target();
    std::unordered_set<std::wstring> labels{label(correct)};
    options_.push_back(correct);
    auto addOptions = [&](std::vector<std::size_t> candidates) {
        std::shuffle(candidates.begin(), candidates.end(), random_);
        for (const auto index : candidates) {
            if (options_.size() == 4) break;
            if (eligible(layer_->places[index]) && labels.insert(label(index)).second) {
                options_.push_back(index);
            }
        }
    };
    addOptions(eligible_);
    if (options_.size() < 4) {
        std::vector<std::size_t> candidates(layer_->places.size());
        std::iota(candidates.begin(), candidates.end(), 0);
        addOptions(std::move(candidates));
    }
    std::shuffle(options_.begin(), options_.end(), random_);
}

} // namespace geography
