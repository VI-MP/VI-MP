// Resources' own pages of the pause menu (pause_sheet.h): what SetPauseMenuPage takes, and with VIMP_SAMPLE_PAUSE_MENU
// (the game's pause_menu_main layout, extracted from your own copy) the page as it is built into the menu. No game.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "third_party/modsdk/rbf.cpp"
#include "third_party/modsdk/pause_menu.cpp"
#include "pause_sheet.cpp"

namespace ps = pause_sheet;
namespace pm = modsdk::pause_menu;
using modsdk::rbf::Node;

static int g_checks = 0, g_failures = 0;
static void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) ++g_failures, std::printf("FAIL: %s\n", what.c_str());
}
static bool says(const char* got, std::string_view want) { return got && want == got; }

static ps::Group keys(size_t n) {
    ps::Group g;
    g.label = "On foot";
    for (size_t i = 0; i < n; ++i) g.keys.push_back({"F" + std::to_string(i), "Does " + std::to_string(i), {}});
    return g;
}
static ps::Group words(std::string text) {
    ps::Group g;
    g.label = "Rules", g.title = "The rules", g.text = std::move(text);
    return g;
}
static ps::Sheet sheet(std::vector<ps::Group> groups) { return {"My page", "Topics", "", std::move(groups)}; }

static void rules() {
    const int a = 0, b = 0;
    check(!ps::set(&a, "keys", sheet({keys(3), words("One.\nTwo.")})), "keys and a text");
    check(ps::all().size() == 1, "one page");
    check(!ps::set(&a, "keys", sheet({keys(1)})) && ps::all().size() == 1 && ps::all()[0].groups.size() == 1, "the same id replaces it");
    check(!ps::set(&b, "keys", sheet({words("x")})) && ps::all().size() == 2, "another resource has its own");
    ps::remove(&b, "other");
    check(ps::all().size() == 2, "removing one that is not there");
    ps::release(&a);
    check(ps::all().size() == 1 && ps::all()[0].groups[0].text == "x", "a stopped resource takes its pages along");
    ps::remove(&b, "keys");
    check(ps::all().empty(), "removed");

    check(says(ps::set(&a, "", sheet({keys(1)})), "invalid_id"), "no id");
    check(says(ps::set(&a, "x", sheet({})), "invalid_groups"), "no groups");
    check(says(ps::set(&a, "x", sheet(std::vector<ps::Group>(ps::kMostGroups + 1, keys(1)))), "invalid_groups"), "too many groups");
    check(says(ps::set(&a, "x", sheet({keys(ps::kMostKeys + 1)})), "too_many_keys"), "too many keys");
    ps::Group both = keys(1);
    both.text = "x";
    check(says(ps::set(&a, "x", sheet({both})), "keys_or_text"), "keys and a text in one group");
    check(says(ps::set(&a, "x", sheet({words(std::string(ps::kMostWords + 1, 'x'))})), "text_too_long"), "a long text");
    check(says(ps::set(&a, "x", sheet({words(std::string(ps::kMostRows, '\n'))})), "text_too_long"), "too many lines");
    std::string accents;
    for (size_t i = 0; i < ps::kMostWords; ++i) accents += "\xC4\x85";
    check(!ps::set(&a, "x", sheet({words(accents)})), "letters are counted, not bytes");
    ps::Group none = keys(1);
    none.keys[0].cap.clear();
    check(says(ps::set(&a, "x", sheet({none})), "invalid_key"), "a key without a name or a picture");
    ps::Sheet untitled = sheet({keys(1)});
    untitled.title.clear();
    check(says(ps::set(&a, "x", untitled), "invalid_title"), "no title");
    for (size_t i = 1; i < ps::kMostSheets; ++i) check(!ps::set(&b, std::to_string(i), sheet({keys(1)})), "room for one more");
    check(says(ps::set(&b, "last", sheet({keys(1)})), "too_many_pages"), "too many pages");
    ps::release(&a), ps::release(&b);
}

static size_t count(const Node& n, std::string_view name, std::string_view text) {
    size_t c = n.name == name && n.text() == text;
    for (const Node& child : n.children) c += count(child, name, text);
    return c;
}

static void built() {
    const char* path = std::getenv("VIMP_SAMPLE_PAUSE_MENU");
    if (!path || !*path) return void(std::puts("SKIPPED the build: VIMP_SAMPLE_PAUSE_MENU is not set"));
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> in((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    ps::Group drawn = keys(5);
    drawn.picture = {"vimp_picture_1", 1024, 316};
    drawn.keys[0].picture = {"vimp_picture_2", 72, 72};
    const ps::Sheet s = sheet({drawn, words("One.\n\nTwo.")});
    pm::Page page{s.title, {}, true, ""};
    for (const auto& g : s.groups) {
        pm::Entry e;
        e.label = g.label;
        page.entries.push_back(e);
    }
    page.finish = [&](Node& node, const std::string& name, std::string* error) { return ps::finish(node, name, s, error); };
    std::vector<uint8_t> out, again;
    std::string error;
    check(pm::build(in.data(), in.size(), {page}, out, &error), "the menu builds: " + error);
    modsdk::rbf::Document doc;
    check(modsdk::rbf::parse(out.data(), out.size(), doc, &error), "it reads back: " + error);
    check(modsdk::rbf::write(doc, again, &error) && again == out, "it round-trips");
    Node& root = doc.root;
    check(count(root, "Style", "DUSTY_NEON_RIGHT_TOP_GRADIENT") == 1, "Settings' background");
    check(count(root, "Name", "PAN_Side_0") == 1 && count(root, "Name", "PAN_Side_1") == 1, "a side for each entry");
    check(count(root, "Texture", "vimp_picture_1") == 1 && count(root, "Texture", "vimp_picture_2") == 1, "the pictures");
    check(count(root, "Name", "TXT_Cap") == 4 && count(root, "Name", "IMG_Cap") == 1, "the keys: drawn, or the resource's picture");
    check(count(root, "RawText", "One.") == 1 && count(root, "RawText", "Two.") == 1 && count(root, "Name", "PAN_Gap_1") == 1,
          "the text's lines, an empty one between them");
    check(count(root, "RawText", "The rules") == 1 && count(root, "RawText", "On foot") == 2, "a title, or the entry's label");
    check(count(root, "Name", "SS_SaveGame_Index_Open") == 1 && count(root, "Name", "GRD_Build_Number") == 2, "the game's own page stays");
}

int main() {
    rules();
    built();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures != 0;
}
