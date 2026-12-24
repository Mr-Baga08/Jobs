// Backups: one tar file with everything Jobs needs to run again. Its contents.json says what each thing is and where it was.
#pragma once
#include "checker.hpp"
#include "people.hpp"

namespace jobs {

// Writes a backup to standard output.
void backup_to_stdout(Checker& checker, People& people);
// Writes a backup into the folder as jobs-YYYY-MM-DD-HHMMSS.tar, then keeps only the newest `keep` backup files there. Returns the file's name.
Text backup_to_folder(Checker& checker, People& people, const fs::path& folder, size_t keep);
// Puts a backup back into an empty Jobs. Refuses, before changing anything, if a place in the backup already exists.
void restore_backup(Checker& checker, People& people, const fs::path& file);

}  // namespace jobs
