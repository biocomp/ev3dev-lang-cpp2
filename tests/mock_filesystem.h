#pragma once

#include <ev3dev.h>
#include <exception>
#include <functional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace test_support {
class MockFileSystem : public ev3dev::ISystem {
public:
    using WriteCallback = std::function<void(const std::string&)>;

    void on_write(const std::string& path, WriteCallback callback) {
        outputs_[path].buffer.callback = std::move(callback);
    }

    void check_callbacks() const {
        for (const auto& entry : outputs_) {
            if (entry.second.buffer.error) {
                std::rethrow_exception(entry.second.buffer.error);
            }
        }
    }

    const std::string& get_sys_root() const override { return sys_root; }

    ev3dev::file_istream& OpenForRead(const std::string& path) const override {
        auto& input{inputs_[path]};
        input.prepare(path);
        return input;
    }

    ev3dev::file_ostream& OpenForWrite(const std::string& path) const override {
        auto& output{outputs_[path]};
        output.prepare(path);
        return output;
    }

    void ListFiles(ev3dev::zstring_ref dir, const std::function<bool(ev3dev::zstring_ref)>& visit) const override {
        const auto found{dirs.find(std::string{dir.c_str(), dir.size()})};
        if (found == dirs.end()) {
            return;
        }

        for (const auto& name : found->second) {
            if (! visit(name)) {
                break;
            }
        }
    }

protected:
    std::string add_device_directory(const std::string& category, const std::string& name) {
        const auto parent{sys_root + "/" + category + "/"};
        dirs[parent].push_back(name);
        return parent + name + "/";
    }

    void set_file_value(const std::string& path, const std::string& value) {
        inputs_[path].stream.str(value);
    }

private:
    // The EV3 driver inserts one value per attribute write. Flush after the
    // insertion so a multi-digit number reaches the callback as one value.
    struct Buffer : std::stringbuf {
    public:
        int sync() override {
            try {
                const auto value{str()};
                str({});
                if (callback && ! value.empty()) {
                    callback(value);
                }
            } catch (...) {
                // unitbuf flushes from a destructor. Propagate failures outside it.
                error = std::current_exception();
                return -1;
            }

            return 0;
        }

        WriteCallback callback{};
        std::exception_ptr error{};
    };

    struct Output : ev3dev::file_ostream {
    public:
        Output() { stream.setf(std::ios::unitbuf); }
        bool is_open() const override { return true; }
        void close() override {}
        void clear() override { stream.clear(); }
        void prepare(const std::string&) override { clear(); }
        std::ostream& get() override { return stream; }
        const std::ostream& get() const override { return stream; }

        Buffer buffer{};
        std::ostream stream{&buffer};
    };

    struct Input : ev3dev::file_istream {
    public:
        bool is_open() const override { return true; }
        void close() override {}
        void clear() override { stream.clear(); }
        void prepare(const std::string&) override {
            clear();
            stream.seekg(0);
        }
        std::istream& get() override { return stream; }
        const std::istream& get() const override { return stream; }

        std::istringstream stream{};
    };

    const std::string sys_root{"/some/sys/root"};
    std::unordered_map<std::string, std::vector<std::string>> dirs{};
    mutable std::unordered_map<std::string, Output> outputs_{};
    mutable std::unordered_map<std::string, Input> inputs_{};
};
} // namespace test_support
