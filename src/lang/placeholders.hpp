// placeholders.hpp · the `{…}` of a template: checks them when the file is loaded.
//
//   {input}               the input text                {item}, {item.field}   the item of an `over`
//   {step.field}          the output of a step          {name}                 a text declared with `text name = "…"`
//   {a.field | b.field}   of whichever step ran         {{ and }}              literal braces
#pragma once

#include <map>
#include <string>
#include <vector>

#include "lang/syntax.hpp"

namespace rudo {

// The texts declared at flow level, by name.
using SharedTexts = std::map<std::string, std::string>;

struct Placeholders {
    bool input = false, item = false;
    std::vector<PromptRef> refs;  // the ones that name a step or a field of the item

    bool any() const { return input || item || !refs.empty(); }
};

// Reads the placeholders of a template and reports the wrong ones. `what` names it in the messages ("the prompt").
Placeholders scan_placeholders(SyntaxReader& reader, const Token& text, const SharedTexts& shared, const std::string& what);

// Puts the shared texts in their place. The rest of the placeholders stay as they are.
std::string expand_shared_texts(const std::string& text, const SharedTexts& shared);

}  // namespace rudo
