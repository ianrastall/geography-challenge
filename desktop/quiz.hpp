#pragma once

#include "atlas.hpp"
#include <optional>
#include <random>

namespace geography {

enum class Mode { learn, locate, capitals, flags };

class Round {
public:
    explicit Round(unsigned seed = std::random_device{}()) : random_(seed) {}

    void start(const Layer& layer, const std::vector<std::size_t>& visible, Mode mode);
    [[nodiscard]] bool answer(std::size_t place);
    void next();

    [[nodiscard]] bool done() const { return current_ >= questions_.size(); }
    [[nodiscard]] bool answered() const { return picked_.has_value(); }
    [[nodiscard]] std::optional<std::size_t> picked() const { return picked_; }
    [[nodiscard]] std::size_t target() const { return questions_.at(current_); }
    [[nodiscard]] std::size_t question() const { return current_ + 1; }
    [[nodiscard]] std::size_t total() const { return questions_.size(); }
    [[nodiscard]] std::size_t score() const { return score_; }
    [[nodiscard]] const std::vector<std::size_t>& options() const { return options_; }

private:
    [[nodiscard]] bool eligible(const Place& place) const;
    void buildOptions();

    std::mt19937 random_;
    const Layer* layer_{};
    Mode mode_{Mode::learn};
    std::vector<std::size_t> eligible_, questions_, options_;
    std::size_t current_{}, score_{};
    std::optional<std::size_t> picked_;
};

} // namespace geography
