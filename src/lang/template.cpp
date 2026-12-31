#include "lang/template.hpp"

namespace rudo {

std::string render_template(std::string_view tmpl, const RefResolver& resolve) {
    std::string out;
    for (std::size_t i = 0; i < tmpl.size();) {
        if (tmpl.substr(i, 2) == "{{") {
            out += '{';
            i += 2;
        } else if (tmpl.substr(i, 2) == "}}") {
            out += '}';
            i += 2;
        } else if (tmpl[i] == '{') {
            const std::size_t close = tmpl.find('}', i + 1);
            if (close == std::string_view::npos) {
                out += tmpl[i++];
                continue;
            }
            const std::string name(tmpl.substr(i + 1, close - i - 1));
            const std::optional<std::string> v = resolve(name);
            out += v ? *v : "(missing " + name + ")";
            i = close + 1;
        } else {
            out += tmpl[i++];
        }
    }
    return out;
}

}  // namespace rudo
