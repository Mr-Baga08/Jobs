// What Jobs knows about PLC code. A mistake here can move a machine, so anything that might belong together is a conflict.
#pragma once
#include <set>

#include "blocks.hpp"
#include "scan.hpp"

namespace jobs {

enum class PlcFile {
    NONE,
    ROCKWELL,
    TWINCAT,
    AUTOMATION_STUDIO,  // the XML files of a B&R project
    STRUCTURED_TEXT,    // also Automation Basic, and B&R's variable, type, function and mapping files
    VALUES,             // values for a controller, one line each
    OTHER               // recognised, but never united
};
PlcFile plc_file(View text, const Text& path);

// The tags that a rung or a line of Rockwell code names, in capitals.
std::set<Text> operands(View logic);
bool share_operands(const std::set<Text>& one, const std::set<Text>& other);

// Divide it into function blocks and their variables. A body of statements stays one piece.
std::vector<Part> divide_structured_text(const std::vector<ScannedLine>& lines);

// Whether two sides of a structured text file changed statements of one function block that name the same variables.
bool touch_the_same_logic(View base, const std::vector<View>& sides, const Text& path);

// Whether the safety program differs. Only a qualified person may accept that.
bool changes_safety(View before, View after, const Text& path);

// Rungs and lines are counted from 0. Without the numbers, adding one does not seem to change all that follow.
Text without_numbers(View rockwell);
Text with_numbers(View rockwell);

}  // namespace jobs
