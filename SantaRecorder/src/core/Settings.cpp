#include "Settings.h"

#include <algorithm>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace {
const char* kHeader = "# SantaRecorder settings v1";
const char* kFooter = "# end";

fs::path withSuffix(fs::path p, const char* suffix) {
    p += suffix;
    return p;
}

// Só aceita arquivos completos (cabeçalho e rodapé), para detectar truncamento.
bool parse(const fs::path& file, std::map<std::string, std::string>& out) {
    std::ifstream in(file, std::ios::binary);
    std::string line;
    if (!in || !std::getline(in, line) || line != kHeader) return false;
    std::map<std::string, std::string> values;
    while (std::getline(in, line)) {
        if (line == kFooter) {
            out = std::move(values);
            return true;
        }
        const auto eq = line.find('=');
        if (eq != std::string::npos) values[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return false;
}
}  // namespace

Settings::LoadResult Settings::load() {
    std::error_code ec;
    const fs::path backup = withSuffix(file_, ".bak");
    if (parse(file_, values_)) return LoadResult::Loaded;

    const bool mainExists = fs::exists(file_, ec);
    // Preserva o arquivo danificado em vez de sobrescrevê-lo depois.
    if (mainExists) fs::copy_file(file_, withSuffix(file_, ".corrupt"), fs::copy_options::overwrite_existing, ec);

    if (parse(backup, values_)) return LoadResult::FromBackup;
    return mainExists || fs::exists(backup, ec) ? LoadResult::Corrupt : LoadResult::Missing;
}

bool Settings::save() const {
    std::error_code ec;
    if (file_.has_parent_path()) fs::create_directories(file_.parent_path(), ec);

    const fs::path temp = withSuffix(file_, ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << kHeader << '\n';
        for (const auto& [key, value] : values_) out << key << '=' << value << '\n';
        out << kFooter << '\n';
        out.close();
        if (out.fail()) return false;
    }

    std::map<std::string, std::string> previous;
    if (parse(file_, previous))
        fs::copy_file(file_, withSuffix(file_, ".bak"), fs::copy_options::overwrite_existing, ec);

    fs::rename(temp, file_, ec);
    return !ec;
}

std::string Settings::get(const std::string& key, const std::string& fallback) const {
    const auto it = values_.find(key);
    return it == values_.end() ? fallback : it->second;
}

int Settings::getInt(const std::string& key, int fallback, int min, int max) const {
    try {
        return std::clamp(std::stoi(get(key, std::to_string(fallback))), min, max);
    } catch (const std::exception&) {
        return fallback;
    }
}

void Settings::set(const std::string& key, std::string value) {
    value.erase(std::remove_if(value.begin(), value.end(), [](char c) { return c == '\n' || c == '\r'; }),
                value.end());
    values_[key] = std::move(value);
}
