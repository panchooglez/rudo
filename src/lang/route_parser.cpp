#include "lang/route_parser.hpp"

#include "lang/refs.hpp"

namespace rudo {
namespace {

Target read_arrow_target(SyntaxReader& reader) {
    reader.take_symbol("->", "expected '->'");
    return read_target(reader);
}

void read_match_arm(SyntaxReader& reader, Route& route) {
    const Token& key = reader.peek();
    if (reader.accept_word("else")) {
        if (route.otherwise) reader.error(key, "`else` appears twice in the match");
        route.otherwise = read_arrow_target(reader);
        return;
    }
    if (key.kind != Tok::String && !reader.cursor.word("true") && !reader.cursor.word("false")) {
        reader.expected("expected a quoted value, true, false or `else`");
    }
    reader.cursor.next();
    route.arms.push_back({key.text, read_arrow_target(reader), key.line, key.col});
}

void read_match(SyntaxReader& reader, Route& route) {
    const Token& field = reader.peek();
    if (field.kind != Tok::Ident) reader.expected("`match` expects the field it decides on");
    route.kind = Route::Kind::Match;
    route.ref = take_reference(reader.cursor);
    route.line = field.line;
    route.col = field.col;
    reader.take_symbol("{", "expected '{' after `match " + route.ref + "`");
    do {
        read_match_arm(reader, route);
        reader.accept(",");
        if (reader.at_end()) syntax_error(reader.peek(), "missing '}' to close the `match`");
    } while (!reader.accept("}"));
}

void read_when(SyntaxReader& reader, Route& route) {
    route.kind = Route::Kind::When;
    while (reader.cursor.word("when")) {
        const Token& when = reader.cursor.next();
        WhenArm arm;
        arm.line = when.line;
        arm.col = when.col;
        arm.cond = read_expr(reader.cursor);
        arm.target = read_arrow_target(reader);
        route.whens.push_back(std::move(arm));
    }
    if (!reader.accept_word("else")) reader.expected("`when` needs an `else -> target` at the end");
    route.otherwise = read_arrow_target(reader);
}

}  // namespace

Target read_target(SyntaxReader& reader) {
    const Token& word = reader.take_identifier("expected a step, `end` or `reject \"reason\"`");
    Target target;
    target.line = word.line;
    target.col = word.col;
    if (word.text == "end") {
        target.kind = Target::Kind::End;
    } else if (word.text == "reject") {
        target.kind = Target::Kind::Reject;
        target.reason = reader.take_quoted("`reject` expects the reason in quotes").text;
    } else {
        target.kind = Target::Kind::Step;
        target.name = word.text;
    }
    return target;
}

Route read_route(SyntaxReader& reader) {
    Route route;
    route.line = reader.peek().line;
    route.col = reader.peek().col;
    if (reader.accept_word("match")) {
        read_match(reader, route);
    } else if (reader.cursor.word("when")) {
        read_when(reader, route);
    } else {
        route.kind = Route::Kind::Goto;
        route.target = read_target(reader);
    }
    return route;
}

}  // namespace rudo
