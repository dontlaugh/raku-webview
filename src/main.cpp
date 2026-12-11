#include <saucer/smartview.hpp>

#include <rakupp/raku.hpp>

#include <glaze/glaze.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace
{
    std::string read_file(const std::string &path)
    {
        std::ifstream file{path};

        if (!file)
        {
            throw std::runtime_error{"cannot read " + path};
        }

        std::stringstream buffer;
        buffer << file.rdbuf();

        return buffer.str();
    }

    void write_json_string(std::string &out, const std::string &str)
    {
        out += '"';

        for (const unsigned char c : str)
        {
            switch (c)
            {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20)
                {
                    char escaped[8];
                    std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
                    out += escaped;
                }
                else
                {
                    out += static_cast<char>(c);
                }
            }
        }

        out += '"';
    }

    // Raku values come back as a `rakupp::Tree` (null / bool / int / num / str / list / hash), which maps 1:1 to JSON.
    void write_json(std::string &out, const rakupp::Tree &tree)
    {
        struct visitor
        {
            std::string &out;

            void operator()(std::nullptr_t) const
            {
                out += "null";
            }

            void operator()(bool value) const
            {
                out += value ? "true" : "false";
            }

            void operator()(long long value) const
            {
                out += std::to_string(value);
            }

            void operator()(double value) const
            {
                // JSON has no NaN/Inf; do what JSON.stringify does.
                if (!std::isfinite(value))
                {
                    out += "null";
                    return;
                }

                std::ostringstream stream;
                stream.precision(17);
                stream << value;
                out += stream.str();
            }

            void operator()(const std::string &value) const
            {
                write_json_string(out, value);
            }

            void operator()(const std::vector<rakupp::Tree> &list) const
            {
                out += '[';

                for (auto first = true; const auto &item : list)
                {
                    if (!std::exchange(first, false))
                    {
                        out += ',';
                    }

                    write_json(out, item);
                }

                out += ']';
            }

            void operator()(const std::map<std::string, rakupp::Tree> &map) const
            {
                out += '{';

                for (auto first = true; const auto &[key, value] : map)
                {
                    if (!std::exchange(first, false))
                    {
                        out += ',';
                    }

                    write_json_string(out, key);
                    out += ':';
                    write_json(out, value);
                }

                out += '}';
            }
        };

        std::visit(visitor{out}, tree.v);
    }

    // The other direction: JSON arguments from the page become Raku values.
    rakupp::Tree json_to_tree(const glz::generic &json)
    {
        if (json.is_boolean())
        {
            return json.get<bool>();
        }

        if (json.is_number())
        {
            const auto number = json.get<double>();

            // JS only has doubles, hand whole numbers to Raku as Int.
            if (std::nearbyint(number) == number && std::abs(number) < 9e15)
            {
                return static_cast<long long>(number);
            }

            return number;
        }

        if (json.is_string())
        {
            return json.get<std::string>();
        }

        if (json.is_array())
        {
            std::vector<rakupp::Tree> list;

            for (const auto &item : json.get_array())
            {
                list.emplace_back(json_to_tree(item));
            }

            return list;
        }

        if (json.is_object())
        {
            std::map<std::string, rakupp::Tree> map;

            for (const auto &[key, value] : json.get_object())
            {
                map.emplace(key, json_to_tree(value));
            }

            return map;
        }

        return nullptr;
    }

    // Subs are callable from the page unless their name starts with an underscore.
    bool is_public_name(std::string_view name)
    {
        const auto valid = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; };
        return !name.empty() && std::isalpha(static_cast<unsigned char>(name.front())) && std::ranges::all_of(name, valid);
    }

    // Raku++ has one interpreter per process and only one thread may talk to it at a time.
    std::mutex raku_mutex;

    // name -> signature of every sub the page may call. Guarded by `raku_mutex`.
    std::map<std::string, std::string> raku_subs;

    // Asks the interpreter which subs exist in the mainline scope, e.g. {"add": "($a, $b)"}.
    std::map<std::string, std::string> declared_subs()
    {
        static constexpr auto query =
            "MY::.pairs.grep({ .key.starts-with('&') }).map({ .key.substr(1) => .value.signature.gist }).Hash";

        std::map<std::string, std::string> subs;

        // Keep the result alive while iterating, and an empty hash may not come back as one.
        const auto result = rakupp::eval(query);

        if (!result.is_map())
        {
            return subs;
        }

        for (const auto &[name, signature] : result.map())
        {
            subs.emplace(name, signature.str());
        }

        return subs;
    }

    // Throws the interpreter away and starts a new one, so nothing from a previous load survives.
    // Raku++ allows one interpreter per process, but freeing it and creating another is fine.
    void fresh_interpreter()
    {
        auto &session = rakupp::detail::Session::get();

        rk_free(session.rk);
        session.rk = nullptr;
        session.c  = nullptr;

        new (&session) rakupp::detail::Session{};
    }

    // Evaluates every app/*.raku in a fresh interpreter and discovers the subs they declare.
    void load_raku()
    {
        std::vector<std::filesystem::path> files;

        for (const auto &entry : std::filesystem::directory_iterator{APP_DIR})
        {
            if (entry.path().extension() == ".raku")
            {
                files.emplace_back(entry.path());
            }
        }

        std::ranges::sort(files);

        const std::lock_guard lock{raku_mutex};

        // Whatever exists before the app is loaded belongs to Raku++ itself, not to the app.
        static const auto builtin = declared_subs();
        static auto loaded        = false;

        // A reload starts from scratch, so subs that were deleted from the files disappear.
        if (std::exchange(loaded, true))
        {
            fresh_interpreter();
        }

        const auto discover = []
        {
            raku_subs = declared_subs();
            std::erase_if(raku_subs, [](const auto &sub) { return builtin.contains(sub.first) || !is_public_name(sub.first); });
        };

        try
        {
            for (const auto &file : files)
            {
                rakupp::eval(read_file(file.string()));
            }
        }
        catch (...)
        {
            // A broken file stops the load; keep the list honest about what did get defined.
            discover();
            throw;
        }

        discover();
    }

    // The one native function behind every `raku.<name>(...)` call in the page (see app/raku.js).
    std::expected<std::string, std::string> raku_call(const std::string &name, const std::string &args_json)
    {
        try
        {
            glz::generic args;

            if (glz::read_json(args, args_json) || !args.is_array())
            {
                return std::unexpected{"arguments must be a JSON array"};
            }

            const std::lock_guard lock{raku_mutex};

            if (!raku_subs.contains(name))
            {
                return std::unexpected{"no such Raku function: " + name};
            }

            const auto result = rakupp::call(name, json_to_tree(args).list());

            std::string json;
            write_json(json, result);

            return json;
        }
        catch (const std::exception &error)
        {
            // Rejects the JS promise, e.g. when the Raku code dies.
            return std::unexpected{error.what()};
        }
    }
} // namespace

coco::stray start(saucer::application *app)
{
    auto window  = saucer::window::create(app).value();
    auto webview = saucer::smartview::create({.window = window});

    webview->expose("raku_call", raku_call);

    webview->expose("raku_subs",
                    []
                    {
                        const std::lock_guard lock{raku_mutex};

                        std::map<std::string, rakupp::Tree> subs{raku_subs.begin(), raku_subs.end()};

                        std::string json;
                        write_json(json, rakupp::Tree{std::move(subs)});

                        return json;
                    });

    webview->expose("raku_reload",
                    []() -> std::expected<void, std::string>
                    {
                        try
                        {
                            load_raku();
                            return {};
                        }
                        catch (const std::exception &error)
                        {
                            return std::unexpected{error.what()};
                        }
                    });

    webview->expose("raku_version", [] { return rakupp::version(); });

    window->set_title("Raku Webview");
    window->set_size({.w = 640, .h = 720});

    // Defines `window.raku` before any page script runs.
    webview->inject({.code = read_file(APP_DIR "/raku.js"), .run_at = saucer::script::time::creation});

    webview->set_dev_tools(true);
    webview->set_html(read_file(APP_DIR "/index.html"));

    window->show();

    co_await app->finish();
}

int main()
{
    try
    {
        // The first call creates the interpreter.
        load_raku();
    }
    catch (const std::exception &error)
    {
        std::cerr << "raku: " << error.what() << std::endl;
        return 1;
    }

    return saucer::application::create({.id = "raku.webview"})->run(start);
}
