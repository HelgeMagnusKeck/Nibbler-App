#include "DatabaseManager.h"

#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"

#include <cstdlib>

#include <sqlite3.h>

namespace nibbler {

namespace {

// Runs a statement that returns no rows; false, the reason logged, when
// SQLite refuses it.
bool execute(sqlite3* db, const char* sql)
{
    char* error = nullptr;
    const bool ok = sqlite3_exec(db, sql, nullptr, nullptr, &error) == SQLITE_OK;
    if (!ok)
        logWarning(lcSettings) << sql << "failed:"
                               << (error ? error : sqlite3_errmsg(db));
    sqlite3_free(error);
    return ok;
}

// Coerces the text a settings row holds into the Variant its `type`
// column names.
Variant settingsValueFromText(const std::string& raw, const std::string& type)
{
    if (type == "bool")
        return raw == "true";
    if (type == "int")
        return static_cast<long long>(std::atoll(raw.c_str()));
    if (type == "double")
        return std::atof(raw.c_str());
    return raw;
}

// A prepared statement over the database. Parameters bind by name
// (":key"); rows are walked with next() and read with value(column).
class SqlQuery
{
public:
    explicit SqlQuery(sqlite3* db);
    ~SqlQuery();

    SqlQuery(const SqlQuery&) = delete;
    SqlQuery& operator=(const SqlQuery&) = delete;

    bool prepare(const std::string& sql);
    void bindValue(const std::string& name, const Variant& value);

    // Runs a prepared statement (or `sql` directly). For a SELECT, the
    // first row is then available through next().
    bool exec();
    bool exec(const std::string& sql);

    // Advances to the next row; false when there are no more.
    bool next();

    // Column `index` of the current row: an integer, a double, a string
    // or null, whichever SQLite holds.
    Variant value(int index) const;

    const std::string& lastError() const { return m_error; }

private:
    void finalize();

    sqlite3* m_db;
    sqlite3_stmt* m_statement = nullptr;
    std::string m_error;
    bool m_stepped = false;
    bool m_hasRow = false;
};

SqlQuery::SqlQuery(sqlite3* db)
    : m_db(db)
{
}

SqlQuery::~SqlQuery()
{
    finalize();
}

void SqlQuery::finalize()
{
    if (m_statement) {
        sqlite3_finalize(m_statement);
        m_statement = nullptr;
    }
    m_stepped = false;
    m_hasRow = false;
}

bool SqlQuery::prepare(const std::string& sql)
{
    finalize();
    if (!m_db) {
        m_error = "database not open";
        return false;
    }
    if (sqlite3_prepare_v2(m_db, sql.c_str(), -1, &m_statement, nullptr) != SQLITE_OK) {
        m_error = sqlite3_errmsg(m_db);
        m_statement = nullptr;
        return false;
    }
    return true;
}

void SqlQuery::bindValue(const std::string& name, const Variant& value)
{
    if (!m_statement)
        return;
    const int index = sqlite3_bind_parameter_index(m_statement, name.c_str());
    if (index <= 0)
        return;
    if (value.is_null())
        sqlite3_bind_null(m_statement, index);
    else if (value.is_boolean())
        sqlite3_bind_int(m_statement, index, value.get<bool>() ? 1 : 0);
    else if (value.is_number_integer())
        sqlite3_bind_int64(m_statement, index, value.get<long long>());
    else if (value.is_number())
        sqlite3_bind_double(m_statement, index, value.get<double>());
    else {
        const std::string text = toString(value);
        sqlite3_bind_text(m_statement, index, text.c_str(), static_cast<int>(text.size()),
                          SQLITE_TRANSIENT);
    }
}

bool SqlQuery::exec()
{
    if (!m_statement) {
        m_error = "no statement prepared";
        return false;
    }
    m_stepped = true;
    const int rc = sqlite3_step(m_statement);
    if (rc == SQLITE_ROW) {
        m_hasRow = true;
        return true;
    }
    m_hasRow = false;
    if (rc == SQLITE_DONE)
        return true;
    m_error = sqlite3_errmsg(m_db);
    return false;
}

bool SqlQuery::exec(const std::string& sql)
{
    if (!prepare(sql))
        return false;
    return exec();
}

bool SqlQuery::next()
{
    if (!m_statement)
        return false;
    if (m_stepped) {
        // The first exec() already stepped once; that row is the first.
        m_stepped = false;
        return m_hasRow;
    }
    const int rc = sqlite3_step(m_statement);
    m_hasRow = rc == SQLITE_ROW;
    return m_hasRow;
}

Variant SqlQuery::value(int index) const
{
    if (!m_statement || !m_hasRow)
        return nullptr;
    switch (sqlite3_column_type(m_statement, index)) {
    case SQLITE_INTEGER:
        return static_cast<long long>(sqlite3_column_int64(m_statement, index));
    case SQLITE_FLOAT:
        return sqlite3_column_double(m_statement, index);
    case SQLITE_NULL:
        return nullptr;
    default: {
        // UTF-8, whatever was stored: the file is outside the process, and
        // text that is not would come out of ImGui as garbage and make
        // nlohmann/json throw when it is written.
        const unsigned char* text = sqlite3_column_text(m_statement, index);
        return Paths::asUtf8(std::string(text ? reinterpret_cast<const char*>(text) : ""));
    }
    }
}

} // namespace

DatabaseManager::~DatabaseManager()
{
    close();
}

bool DatabaseManager::open(const std::string& dbPath)
{
    Paths::makePath(Paths::parentDir(dbPath));

    if (sqlite3_open(dbPath.c_str(), &m_db) != SQLITE_OK) {
        logWarning(lcSettings) << "failed to open database:"
                               << (m_db ? sqlite3_errmsg(m_db) : "unknown");
        if (m_db) {
            sqlite3_close(m_db);
            m_db = nullptr;
        }
        return false;
    }

    createTable();
    return true;
}

void DatabaseManager::close()
{
    if (m_db) {
        // A transaction still open is committed rather than lost with the
        // connection: what was written under it is what the application
        // holds. Quietly, since the destructor closes it too and nothing
        // may be thrown from there.
        if (sqlite3_get_autocommit(m_db) == 0)
            sqlite3_exec(m_db, "COMMIT", nullptr, nullptr, nullptr);
        sqlite3_close(m_db);
        m_db = nullptr;
    }
    m_transactionDepth = 0;
}

void DatabaseManager::beginTransaction()
{
    if (!m_db)
        return;
    if (m_transactionDepth++ > 0)
        return;
    // One a refused COMMIT left open is carried on: these writes go in
    // with it.
    if (sqlite3_get_autocommit(m_db) == 0)
        return;
    execute(m_db, "BEGIN");
}

void DatabaseManager::commitTransaction()
{
    if (!m_db || m_transactionDepth == 0)
        return;
    if (--m_transactionDepth > 0)
        return;
    // Where the BEGIN was refused, the writes went in one by one and there
    // is nothing to commit.
    if (sqlite3_get_autocommit(m_db) != 0)
        return;
    // Refused -- the file locked by another connection -- it stays open,
    // and the next COMMIT, or the database closing, writes it.
    execute(m_db, "COMMIT");
}

void DatabaseManager::createTable()
{
    SqlQuery query(m_db);
    query.exec(
        "CREATE TABLE IF NOT EXISTS settings ("
        "  key      TEXT PRIMARY KEY,"
        "  value    TEXT NOT NULL,"
        "  category TEXT NOT NULL,"
        "  type     TEXT NOT NULL DEFAULT 'string'"
        ")");
}

bool DatabaseManager::setValue(const std::string& key, const Variant& value,
                               const std::string& category, const std::string& type)
{
    if (!m_db)
        return false;

    SqlQuery query(m_db);
    query.prepare(
        "INSERT OR REPLACE INTO settings (key, value, category, type) "
        "VALUES (:key, :value, :category, :type)");
    query.bindValue(":key", key);
    query.bindValue(":value", toString(value));
    query.bindValue(":category", category);
    query.bindValue(":type", type);

    if (!query.exec()) {
        logWarning(lcSettings) << "failed to set value for" << key << ":" << query.lastError();
        return false;
    }
    return true;
}

Variant DatabaseManager::getValue(const std::string& key, const std::string& type) const
{
    if (!m_db)
        return nullptr;

    SqlQuery query(m_db);
    query.prepare("SELECT value FROM settings WHERE key = :key");
    query.bindValue(":key", key);

    if (!query.exec() || !query.next())
        return nullptr;

    return settingsValueFromText(toString(query.value(0)), type);
}

VariantMap DatabaseManager::getAll() const
{
    VariantMap result = VariantMap::object();
    if (!m_db)
        return result;

    SqlQuery query(m_db);
    query.exec("SELECT key, value, type FROM settings");

    while (query.next()) {
        const std::string key = toString(query.value(0));
        const std::string raw = toString(query.value(1));
        const std::string type = toString(query.value(2));
        result[key] = settingsValueFromText(raw, type);
    }
    return result;
}

} // namespace nibbler
