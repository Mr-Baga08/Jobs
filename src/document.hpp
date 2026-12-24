// Unite edits of one JSON or PLC file by its structure: a component, tag, routine or rung is edited, added or removed as a
// whole, wherever it stands in the file.
#pragma once
#include "unite.hpp"

namespace jobs {

// Nothing if this file has no structure to go by; it is then united as ordinary text.
// A United without text means that a person or agent must decide.
std::optional<std::optional<Text>> unite_documents(const Text& base, const Texts& sides, const Text& path);

}  // namespace jobs
