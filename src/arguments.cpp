#include "arguments.hpp"

#include <algorithm>

namespace jobs {

Arguments::Arguments(const Texts& words, const Texts& values, const std::vector<Option>& options) {
    size_t position = 0;
    for (size_t i = 0; i < words.size(); ++i) {
        const Text& word = words[i];
        if (position + 1 == values.size() && values[position].ends_with("...")) {  // takes everything that is left
            given_[values[position++]] = join({words.begin() + static_cast<long>(i), words.end()}, " ");
            break;
        }
        if (word.starts_with('-') && word.size() > 1) {
            const Text name = word.substr(0, word.find('='));
            auto option = std::ranges::find(options, name, &Option::name);
            if (option == options.end()) throw UsageError("unknown option " + name);
            if (option->placeholder.empty() && word != name) throw UsageError(name + " takes no value");
            if (option->placeholder.empty()) given_[name] = "yes";
            else if (word != name) given_[name] = word.substr(name.size() + 1);
            else if (++i < words.size()) given_[name] = words[i];
            else throw UsageError(name + " needs a value");
        } else {
            if (position == values.size()) throw UsageError("unexpected '" + word + "'");
            given_[values[position++]] = word;
        }
    }
    for (; position < values.size(); ++position)
        if (!values[position].starts_with('[')) throw UsageError(values[position] + " is missing");
    for (const Option& option : options) {
        if (option.required && !has(option.name)) throw UsageError(option.name + " is missing");
        if (!option.preset.empty()) given_.try_emplace(option.name, option.preset);
    }
}

Text Arguments::operator[](const Text& name) const {
    auto found = given_.find(name);
    return found == given_.end() ? "" : found->second;
}

}  // namespace jobs
