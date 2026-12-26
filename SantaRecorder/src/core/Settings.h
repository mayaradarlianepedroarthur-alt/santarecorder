#pragma once
#include <filesystem>
#include <map>
#include <string>

// Armazenamento chave=valor com escrita atômica e cópia de segurança.
class Settings {
public:
    enum class LoadResult { Loaded, FromBackup, Missing, Corrupt };

    explicit Settings(std::filesystem::path file) : file_(std::move(file)) {}

    LoadResult load();
    bool save() const;

    std::string get(const std::string& key, const std::string& fallback = "") const;
    int getInt(const std::string& key, int fallback, int min, int max) const;
    void set(const std::string& key, std::string value);
    void setInt(const std::string& key, int value) { set(key, std::to_string(value)); }

    const std::filesystem::path& file() const { return file_; }

private:
    std::filesystem::path file_;
    std::map<std::string, std::string> values_;
};
