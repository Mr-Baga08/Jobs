// Read a JSON or XML file as a tree whose parts still point into the text, so that unchanged parts stay exactly as they were.
#pragma once
#include <optional>

#include "base.hpp"

namespace jobs {

struct Node {
    enum Kind { VALUE, SET, LIST };  // the order of the children matters only in a list
    Kind kind = VALUE;
    Text name;                    // what it is called, such as a JSON key or "Routine Main"; empty if nothing names it
    View text;                    // all of it
    View gap = {};                // the blanks before it
    View head = {}, tail = {};    // a container is its head, its children, the last gap and its tail
    View last_gap = {};
    std::vector<Node> children = {};

    const Node* child(View wanted) const;
};

std::optional<Node> read_json(View text);
std::optional<Node> read_xml(View text);  // an element's first child holds its attributes

Text unquote(View json_string);
Text quote(View text);  // the way Ignition writes it

}  // namespace jobs
