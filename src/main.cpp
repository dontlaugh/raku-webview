#include <saucer/smartview.hpp>

#include <rakupp/raku.hpp>

#include <cstdio>
#include <expected>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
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

    // Raku++ has one interpreter per process and only one thread may talk to it at a time.
    std::mutex raku_mutex;
} // namespace

coco::stray start(saucer::application *app)
{
    auto window  = saucer::window::create(app).value();
    auto webview = saucer::smartview::create({.window = window});

    webview->expose("greet",
                    [](const std::string &name) -> std::expected<std::string, std::string>
                    {
                        try
                        {
                            const std::lock_guard lock{raku_mutex};
                            const auto result = rakupp::call("greet", {name});

                            std::string json;
                            write_json(json, result);

                            return json;
                        }
                        catch (const std::exception &error)
                        {
                            // Rejects the JS promise, e.g. when the Raku code dies.
                            return std::unexpected{error.what()};
                        }
                    });

    webview->expose("raku_version", [] { return rakupp::version(); });

    window->set_title("Raku Webview");
    window->set_size({.w = 640, .h = 480});

    webview->set_dev_tools(true);
    webview->set_html(read_file(APP_DIR "/index.html"));

    window->show();

    co_await app->finish();
}

int main()
{
    try
    {
        // The first call creates the interpreter; `eval` keeps state, so `greet` stays defined.
        rakupp::eval(read_file(APP_DIR "/app.raku"));
    }
    catch (const std::exception &error)
    {
        std::cerr << "raku: " << error.what() << std::endl;
        return 1;
    }

    return saucer::application::create({.id = "raku.webview"})->run(start);
}
