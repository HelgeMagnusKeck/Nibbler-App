#pragma once

#include "core/Variant.h"

#include <string>

struct sqlite3;

namespace nibbler {

// The settings database: one SQLite file holding a single key/value table,
// `settings`, with each row's type beside its value.
class DatabaseManager
{
public:
    DatabaseManager() = default;
    ~DatabaseManager();

    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    // Opens (or creates) the SQLite file at `dbPath`, and its folder, and
    // ensures the `settings` table exists. False if the file cannot be
    // opened.
    bool open(const std::string& dbPath);
    void close();
    bool isOpen() const { return m_db != nullptr; }

    // Inserts or updates one row in `settings`. `type` is "bool", "int",
    // "double" or "string", used by getValue() to coerce the stored text
    // back to a Variant of the right type.
    bool setValue(const std::string& key, const Variant& value, const std::string& category,
                  const std::string& type);
    // Reads one row by key. Null when the key is absent.
    Variant getValue(const std::string& key, const std::string& type) const;
    // Every row, key -> Variant, typed by each row's `type` column.
    VariantMap getAll() const;

    // One transaction around many writes, so that writing every setting
    // there is costs one commit rather than one each. The pairs nest: only
    // the outermost begins and commits. Both do nothing while no database
    // is open, and a refusal is logged rather than thrown.
    void beginTransaction();
    void commitTransaction();

private:
    void createTable();

    sqlite3* m_db = nullptr;
    // How deep the beginTransaction() calls not yet committed are nested.
    int m_transactionDepth = 0;
};

} // namespace nibbler
