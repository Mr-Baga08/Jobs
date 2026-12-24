#include "verdict.hpp"

#include <expat.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>

namespace jobs {

namespace {
struct TestCase {
    Text name;
    bool broken = false, skipped = false;
};

struct ReportReader {
    std::vector<TestCase> cases;
    int depth = 0, case_depth = 0;  // case_depth is 0 outside a test case

    void open(View element, const char** attributes) {
        ++depth;
        if (element == "testcase" && !case_depth) {
            Text group, name;
            for (; *attributes; attributes += 2) {
                if (View(attributes[0]) == "classname") group = attributes[1];
                if (View(attributes[0]) == "name") name = attributes[1];
            }
            cases.push_back({group + "." + name});
            case_depth = depth;
        } else if (case_depth && depth == case_depth + 1) {
            if (element == "failure" || element == "error") cases.back().broken = true;
            if (element == "skipped") cases.back().skipped = true;
        }
    }
    void close() {
        if (depth-- == case_depth) case_depth = 0;
    }
};
}  // namespace

// Nothing if the report is not complete and valid XML.
static std::optional<std::vector<TestCase>> read_report(View report) {
    std::unique_ptr<XML_ParserStruct, decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr), XML_ParserFree);
    ReportReader reader;
    XML_SetUserData(parser.get(), &reader);
    XML_SetElementHandler(
        parser.get(),
        [](void* data, const char* element, const char** attributes) { static_cast<ReportReader*>(data)->open(element, attributes); },
        [](void* data, const char*) { static_cast<ReportReader*>(data)->close(); });
    if (XML_Parse(parser.get(), report.data(), static_cast<int>(report.size()), 1) != XML_STATUS_OK) return std::nullopt;
    return std::move(reader.cases);
}

static Text describe(const Execution& execution) {
    return execution.ended == "exit-code" ? "exit code " + std::to_string(execution.exit_code) : execution.ended;
}

Verdict judge(const Check& check, const Execution& execution, View report) {
    auto cases = read_report(report);
    if (!cases) return {"inconclusive", "no usable test report (" + describe(execution) + ")"};
    const Text all = " of " + std::to_string(cases->size()) + " tests ";

    Texts broken;
    for (const TestCase& test : *cases)
        if (test.broken) broken.push_back(test.name);
    if (!broken.empty()) {
        Text number = std::to_string(broken.size());
        broken.resize(std::min<size_t>(broken.size(), 5));
        return {"fail", number + all + "failed: " + join(broken, ", ")};
    }
    if (execution.ended != "success" || execution.exit_code != 0)
        return {"inconclusive", "the command did not finish cleanly (" + describe(execution) + ")"};

    std::set<Text> completed;
    for (const TestCase& test : *cases)
        if (!test.skipped) completed.insert(test.name);
    if (completed.empty()) return {"inconclusive", "no tests ran"};
    Texts missing;
    for (const Text& test : std::set<Text>(check.required_tests.begin(), check.required_tests.end()))
        if (!completed.contains(test)) missing.push_back(test);
    if (!missing.empty()) return {"inconclusive", "required tests did not run: " + join(missing, ", ")};
    auto skipped = std::ranges::count_if(*cases, &TestCase::skipped);
    if (skipped && !check.allow_skips) return {"inconclusive", std::to_string(skipped) + all + "were skipped"};
    return {"pass", std::to_string(completed.size()) + " tests passed"};
}

}  // namespace jobs
