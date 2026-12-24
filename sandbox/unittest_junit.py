"""Run standard unittest discovery and write /report.xml. This file runs inside the sandbox."""
import sys
import unittest
import xml.etree.ElementTree as ElementTree
from pathlib import Path


class RecordingResult(unittest.TextTestResult):
    def __init__(self, *arguments, **options):
        super().__init__(*arguments, **options)
        self.started = []

    def startTest(self, test):
        super().startTest(test)
        self.started.append(test.id())


def unreached_files(pattern):
    """Test files that discovery passed over without a word, usually because a folder has no __init__.py."""
    loaded = {Path(module.__file__).resolve() for module in sys.modules.values() if getattr(module, "__file__", None)}
    return [path for path in sorted(Path(".").rglob(pattern)) if path.resolve() not in loaded]


def write_report(result, unreached, path):
    problems = {test_id: None for test_id in result.started}
    problems |= {f"{file}.not_loaded": ("skipped", "its folder needs an __init__.py") for file in unreached}
    problems |= {test.id(): ("skipped", reason) for test, reason in result.skipped}
    problems |= {test.id(): ("skipped", "expected to fail") for test, _ in result.expectedFailures}
    problems |= {test.id(): ("failure", "unexpected success") for test in result.unexpectedSuccesses}
    problems |= {test.id(): ("failure", details) for test, details in result.failures}
    problems |= {test.id(): ("error", details) for test, details in result.errors}

    suite = ElementTree.Element("testsuite")
    for test_id, problem in problems.items():
        class_name, _, name = test_id.rpartition(".")
        case = ElementTree.SubElement(suite, "testcase", classname=class_name, name=name)
        if problem:
            kind, details = problem
            ElementTree.SubElement(case, kind).text = details.encode("ascii", "backslashreplace").decode()
    ElementTree.ElementTree(suite).write(path)


if __name__ == "__main__":
    tests = unittest.defaultTestLoader.discover(".", pattern=sys.argv[1])
    unreached = unreached_files(sys.argv[1])
    for file in unreached:
        print(f"NOT RUN: {file} (its folder needs an __init__.py)", file=sys.stderr)
    outcome = unittest.TextTestRunner(resultclass=RecordingResult).run(tests)
    write_report(outcome, unreached, "/report.xml")
    sys.exit(not outcome.wasSuccessful())
