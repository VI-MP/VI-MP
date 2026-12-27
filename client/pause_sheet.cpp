#include "pause_sheet.h"

#include <algorithm>
#include <mutex>
#include <utility>

namespace pause_sheet {
namespace {
constexpr double kRow = 136.6, kLine = 224, kPicture = 1300, kGap = 48;  // of the layout's 3840 wide units, as in the game's page
namespace rbf = modsdk::rbf;
using rbf::element;
using rbf::make;
using rbf::make_typed;
using rbf::Node;
using rbf::value_bool;
using rbf::value_double;
using rbf::value_int;

struct Owned {
    const void* owner;
    std::string id;
    Sheet sheet;
};
std::mutex g_lock;
std::vector<Owned> g_sheets;

size_t letters(std::string_view s) {
    return static_cast<size_t>(std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

struct Box {
    const char* h = "STRETCH";
    const char* v = "STRETCH";
    double width = 0, height = 0, left = 0, top = 0, right = 0, bottom = 0;
};
Node params(const Box& b) {
    std::vector<Node> c;
    if (b.left != 0) c.push_back(value_double("leftMargin", b.left));
    if (b.top != 0) c.push_back(value_double("topMargin", b.top));
    if (b.right != 0) c.push_back(value_double("rightMargin", b.right));
    if (b.bottom != 0) c.push_back(value_double("bottomMargin", b.bottom));
    if (b.width > 0) c.push_back(value_double("width", b.width));
    if (b.height > 0) c.push_back(value_double("height", b.height));
    c.push_back(element("widthContentMode", b.width > 0 ? "CONTENT_MODE_RAW" : "CONTENT_MODE_AUTO"));
    c.push_back(element("heightContentMode", b.height > 0 ? "CONTENT_MODE_RAW" : "CONTENT_MODE_AUTO"));
    c.push_back(element("horizontalAlignment", std::string("HALIGN_") + b.h));
    c.push_back(element("verticalAlignment", std::string("VALIGN_") + b.v));
    return make("LayoutParams", std::move(c));
}
Node stretch() { return make_typed("SpecializedLayoutParams", "rage__fwuiStretchParams", {element("Stretch", "FILL")}); }
Node cell(int row, int column) {
    std::vector<Node> c;
    if (row) c.push_back(value_int("row", row));
    if (column) c.push_back(value_int("column", column));
    return make_typed("DependencyLayoutParams", "rage__GridChildParams", std::move(c));
}
// size 0: what is left; below 0: as wide as its content.
Node track(double size) {
    if (size == 0) return make("Item", {});
    if (size < 0) return make("Item", {element("type", "SIZING_TYPE_AUTO")});
    return make("Item", {value_double("size", size), element("type", "SIZING_TYPE_PIXEL")});
}
Node grid_of(const std::vector<double>& columns, const std::vector<double>& rows) {
    std::vector<Node> c, r, both;
    for (double s : columns) c.push_back(track(s));
    for (double s : rows) r.push_back(track(s));
    both.push_back(make("columns", std::move(c)));
    both.push_back(make("rows", std::move(r)));
    return make_typed("SpecializedLayoutParams", "rage__GridParams", std::move(both));
}
Node text(const std::string& name, const std::string& words, const char* style, const Box& box, Node place) {
    return make_typed("Item", "UIText", {params(box), std::move(place), element("Style", style), element("Name", name),
                                         element("RawText", words)});
}
Node rounded(double radius) {
    return make("RadiusProperties", {value_double("RadiusX", radius), value_double("RadiusY", radius)});
}
Node solid(const char* color) {
    return make("FillProperties",
                {make_typed("FillParameters", "rage__fwuiSolidColorParameters", {element("Color", color)})});
}

// A key as the game draws one: a light cap with a dark edge and dark letters.
Node cap(const std::string& words, const char* side, Node place) {
    const double wide = letters(words) < 2 ? 60.0 : 40.0 + 26.0 * static_cast<double>(letters(words));
    Node edge = make_typed("Item", "UIRectangle", {params({}), stretch(), element("Name", "RECT_Edge"),
                                                   solid("COLOR_STROKE_DARK"), rounded(12)});
    Box in;
    in.left = in.right = in.top = 4, in.height = 52, in.v = "TOP";
    Node face = make_typed("Item", "UIRectangle", {params(in), stretch(), element("Name", "RECT_Face"),
                                                   solid("COLOR_BACKGROUND_LIGHT"), rounded(9)});
    Box mid;
    mid.h = "CENTER", mid.v = "CENTER";
    Node label = text("TXT_Cap", words, "SETTINGS_TEXT_CONTROLLER_BUTTON_ALIGN_LEFT", mid, cell(0, 0));
    label.children.push_back(element("Color", "COLOR_BACKGROUND_DARK"));
    Box box;
    box.width = wide, box.height = 60, box.h = side, box.v = "CENTER";
    return make_typed("Item", "rage__fwuiPanel", {params(box), std::move(place), element("Name", "PAN_Cap"),
                                                  make("Children", {std::move(edge), std::move(face), std::move(label)})});
}

Node picture(const Picture& p, double height, const char* h, Node place) {
    Box box;
    box.h = h, box.v = "CENTER", box.height = height, box.width = p.height ? height * p.width / p.height : height;
    return make_typed("Item", "UIImage", {params(box), stretch(), std::move(place), element("Name", "IMG_Cap"),
                                          element("TextureDictionary", p.name), element("Texture", p.name)});
}

// The rows of Settings > Control schemes: words then key on the left, key then words on the right.
Node key_row(const Key& key, size_t n, bool left) {
    Box box, words;
    box.height = kRow, box.v = "TOP";
    words.v = "CENTER", words.h = left ? "RIGHT" : "LEFT";
    const char* style = left ? "SETTINGS_TEXT_CONTROLLER_BUTTON_ALIGN_RIGHT" : "SETTINGS_TEXT_CONTROLLER_BUTTON_ALIGN_LEFT";
    const char* side = left ? "RIGHT" : "LEFT";
    Node mark = key.picture.name.empty() ? cap(key.cap, side, cell(0, left ? 2 : 0))
                                         : picture(key.picture, 60, side, cell(0, left ? 2 : 0));
    return make_typed("Item", "rage__fwuiGrid",
                      {params(box), left ? grid_of({0, 22, -1}, {0}) : grid_of({-1, 22, 0}, {0}),
                       element("Name", "GRD_Key_" + std::to_string(n)),
                       make("Children", {std::move(mark), text("TXT_Key", key.text, style, words, cell(0, left ? 0 : 2))})});
}

Node column(const Group& g, size_t from, size_t to, bool left) {
    std::vector<Node> rows;
    for (size_t i = from; i < to; ++i) rows.push_back(key_row(g.keys[i], i, left));
    Box box;
    box.v = "TOP";
    return make_typed("Item", "rage__fwuiStackPanel",
                      {params(box), make_typed("SpecializedLayoutParams", "rage__StackPanelParams", {}), cell(1, left ? 0 : 4),
                       element("Name", left ? "SP_Keys_Left" : "SP_Keys_Right"), make("Children", std::move(rows))});
}

// The accent line from the title down to the picture, fading in.
Node accent_line() {
    const auto stop = [](double at, int alpha) {
        std::vector<Node> c;
        if (at > 0) c.push_back(value_double("Ratio", at));
        c.push_back(element("Color", "COLOR_THEME_ACCENT_PRIMARY"));
        c.push_back(value_int("Alpha", alpha));
        return make("Item", std::move(c));
    };
    Box box;
    box.h = "CENTER", box.v = "TOP", box.width = 4, box.height = kLine;
    std::vector<Node> stops;
    stops.push_back(stop(0, 0)), stops.push_back(stop(0.2, 100)), stops.push_back(stop(1, 100));
    return make_typed("Item", "UIRectangle",
                      {params(box), cell(1, 2), element("Name", "RECT_Line"),
                       make("FillProperties", {make_typed("FillParameters", "rage__fwuiGradientParameters",
                                                          {make("Records", std::move(stops))})})});
}

Node span(Node node, int columns) {
    if (Node* place = node.child("DependencyLayoutParams")) place->children.push_back(value_int("columnSpan", columns));
    return node;
}

bool has_picture(const Group& g) { return !g.picture.name.empty() && g.picture.width && g.picture.height; }
Node picture_of(const Group& g, double wide, double top, double bottom, Node place) {
    Box image;
    image.h = "CENTER", image.v = "TOP", image.top = top, image.bottom = bottom, image.width = wide;
    image.height = wide * g.picture.height / g.picture.width;
    return make_typed("Item", "UIImage", {params(image), stretch(), std::move(place), element("Name", "IMG_Picture"),
                                          element("TextureDictionary", g.picture.name), element("Texture", g.picture.name)});
}

// Keys, as Settings > Control schemes shows them: a title in the middle, a picture under it and the keys on both sides.
Node keys_of(const Group& g, const std::string& title) {
    std::vector<Node> inside;
    Box box;
    box.h = "CENTER", box.v = "TOP", box.top = -16;
    inside.push_back(span(text("TXT_Title", title, "MENU_SUBHEADER", box, cell(0, 0)), 5));
    if (has_picture(g)) {
        inside.push_back(accent_line());
        inside.push_back(picture_of(g, kPicture, kLine + 6, 0, cell(1, 2)));
    }
    const size_t half = (g.keys.size() + 1) / 2;
    inside.push_back(column(g, 0, half, true));
    if (half < g.keys.size()) inside.push_back(column(g, half, g.keys.size(), false));
    return make_typed("Item", "rage__fwuiGrid",
                      {params({}), grid_of({640, 90, kPicture, 90, 0}, {84, 0}), element("Name", "GRD_Keys"),
                       make("Children", std::move(inside))});
}

// Words, as Settings describes an option: a title, a line under it and the text, after a picture if there is one.
Node words_of(const Group& g, const std::string& title) {
    std::vector<Node> inside;
    Box box, line, stack, whole;
    box.v = "TOP", box.top = -16;
    inside.push_back(text("TXT_Title", title, "MENU_SUBHEADER", box, cell(0, 0)));
    line.v = "TOP", line.height = 3;
    inside.push_back(make_typed("Item", "UIRectangle", {params(line), stretch(), cell(1, 0),
                                                        element("Style", "DIVIDER_THEME_GRADIENT"), element("Name", "RECT_Divider")}));
    std::vector<Node> rows;
    if (has_picture(g)) rows.push_back(picture_of(g, kPicture, 0, 40, cell(0, 0)));
    size_t n = 0;
    for (size_t from = 0; from <= g.text.size(); ++n) {
        const size_t end = (std::min)(g.text.find('\n', from), g.text.size());
        std::string row = g.text.substr(from, end - from);
        if (!row.empty() && row.back() == '\r') row.pop_back();
        from = end + 1;
        Box place;
        place.v = "TOP";
        if (row.empty()) {
            place.height = kGap;
            rows.push_back(make_typed("Item", "rage__fwuiPanel", {params(place), element("Name", "PAN_Gap_" + std::to_string(n))}));
            continue;
        }
        place.top = 8;
        Node words = text("TXT_Row_" + std::to_string(n), row, "MENU_TEXT_NEUTRAL_ENABLED", place, cell(0, 0));
        words.children.push_back(element("VAlign", "TOP"));
        words.children.push_back(element("ParagraphStyle", "MULTILINE"));
        rows.push_back(std::move(words));
    }
    stack.v = "TOP";
    inside.push_back(make_typed("Item", "rage__fwuiStackPanel",
                                {params(stack), make_typed("SpecializedLayoutParams", "rage__StackPanelParams", {}), cell(2, 0),
                                 element("Name", "SP_Text"), make("Children", std::move(rows))}));
    whole.left = 440, whole.right = 90;
    return make_typed("Item", "rage__fwuiGrid", {params(whole), grid_of({0}, {72, 44, 0}), element("Name", "GRD_Words"),
                                                 make("Children", std::move(inside))});
}

// What the right side shows while the list's entry n has the focus.
Node side(const std::string& screen, const std::string& page, const Group& g, size_t n) {
    const std::string title = g.title.empty() ? g.label : g.title;
    const std::string focus = screen + ".Children.PREFAB_Options_" + page +
                              ".Children.PAN_Navigation_Container.Children.VB_Navigation_Scaler.Children.GRD_Navigation_"
                              "Content.Children.PAN_Navigation_List_Host.Children.STACK_Navigation_" +
                              page + ".Children.PREFAB_List_Item_Vimp_" + std::to_string(n) +
                              ".BehaviorSet.Behaviors.focusable.Focused";
    Node binding = make("BindingSet",
                        {make("LinkRequests",
                              {make("Item", {make("MemberPath", {element("PathType", "PATH_LOCAL"), element("Path", "Visible")}),
                                             make("BindingSetup", {element("PathType", "PATH_LOCAL"), element("Path", focus)})})})});
    return make_typed("Item", "rage__fwuiPanel",
                      {params({}), std::move(binding), element("Name", "PAN_Side_" + std::to_string(n)),
                       make("Children", {g.keys.empty() ? words_of(g, title) : keys_of(g, title)})});
}

// The ring at the end of an entry, full while it has the focus: Settings' own radio button.
Node ring() {
    Node binding = make(
        "Item", {make("MemberPath", {element("PathType", "PATH_LOCAL"), element("Path", "Style")}),
                 make("BindingSetup", {element("PathType", "PATH_LOCAL"),
                                       element("Path", "^.^.^.^.^.^.BehaviorSet.Behaviors.focusable.Focused")}),
                 make_typed("Converter", "rage__fwuiBoolHashValueConversion",
                            {element("OnTrue", "RADIO_BUTTON_ON"), element("OnFalse", "RADIO_BUTTON_OFF")})});
    Box box, whole;
    box.h = "RIGHT", box.v = "CENTER", box.width = box.height = 64, box.right = 32;
    Node back = make_typed("Item", "UICircle", {params(whole), stretch(), make_typed("DependencyLayoutParams", "rage__GridChildParams",
                                                {value_int("rowSpan", 3), value_int("columnSpan", 3)}), element("Name", "CIR_ButtonBG")});
    Node button = make_typed("Item", "UICircle",
                             {params(whole), make("BindingSet", {make("LinkRequests", {std::move(binding)})}), stretch(),
                              cell(1, 1), element("Style", "RADIO_BUTTON_OFF"), element("Name", "CIR_Button")});
    const auto star = [] { return make("Item", {}); };
    const auto wide = [] { return make("Item", {value_double("size", 4)}); };
    Node grid = make_typed("SpecializedLayoutParams", "rage__GridParams",
                           {make("columns", {star(), wide(), star()}), make("rows", {star(), wide(), star()})});
    return make_typed("Item", "rage__fwuiGrid", {params(box), std::move(grid), cell(0, 2), element("Name", "CIR_Radio_Button"),
                                                 make("Children", {std::move(back), std::move(button)})});
}

bool fail(std::string* error, const char* why) {
    if (error) *error = why;
    return false;
}
void set_text_of(Node& node, const char* what, std::string_view value) {
    if (Node* c = node.child(what)) c->set_text(value);
    else node.children.push_back(element(what, value));
}
void set_visible(Node& node, bool on) {
    node.children.erase(std::remove_if(node.children.begin(), node.children.end(),
                                       [](const Node& c) { return c.kind == Node::Kind::Value && c.name == "Visible"; }),
                        node.children.end());
    node.children.push_back(value_bool("Visible", on));
}
}  // namespace

const char* set(const void* owner, std::string_view id, Sheet sheet) {
    const auto bad = [](const std::string& s) { return letters(s) > kMostText || s.find('\0') != std::string::npos; };
    if (id.empty() || id.size() > 64) return "invalid_id";
    if (sheet.title.empty() || bad(sheet.title) || bad(sheet.heading)) return "invalid_title";
    if (sheet.groups.empty() || sheet.groups.size() > kMostGroups) return "invalid_groups";
    for (const Group& g : sheet.groups) {
        if (g.label.empty() || bad(g.label) || bad(g.title)) return "invalid_groups";
        if (g.keys.size() > kMostKeys) return "too_many_keys";
        if (!g.keys.empty() && !g.text.empty()) return "keys_or_text";
        if (letters(g.text) > kMostWords || std::count(g.text.begin(), g.text.end(), '\n') >= kMostRows) return "text_too_long";
        if (g.text.find('\0') != std::string::npos) return "invalid_text";
        for (const Key& k : g.keys)
            if ((k.cap.empty() && k.picture.name.empty()) || letters(k.cap) > 10 || bad(k.text)) return "invalid_key";
    }
    std::lock_guard<std::mutex> hold(g_lock);
    for (Owned& o : g_sheets)
        if (o.owner == owner && o.id == id) return o.sheet = std::move(sheet), nullptr;
    if (g_sheets.size() >= kMostSheets) return "too_many_pages";
    g_sheets.push_back({owner, std::string(id), std::move(sheet)});
    return nullptr;
}

void remove(const void* owner, std::string_view id) {
    std::lock_guard<std::mutex> hold(g_lock);
    g_sheets.erase(std::remove_if(g_sheets.begin(), g_sheets.end(),
                                  [&](const Owned& o) { return o.owner == owner && o.id == id; }),
                   g_sheets.end());
}

void release(const void* owner) {
    std::lock_guard<std::mutex> hold(g_lock);
    g_sheets.erase(std::remove_if(g_sheets.begin(), g_sheets.end(), [&](const Owned& o) { return o.owner == owner; }),
                   g_sheets.end());
}

std::vector<Sheet> all() {
    std::lock_guard<std::mutex> hold(g_lock);
    std::vector<Sheet> out;
    for (const Owned& o : g_sheets) out.push_back(o.sheet);
    return out;
}

bool finish(Node& page, const std::string& name, const Sheet& sheet, std::string* error) {
    Node* blade = rbf::find_named(page, "PRE_Blade_Background");
    Node* content = rbf::find_named(page, "GRD_Navigation_Content");
    Node* header = rbf::find_named(page, "TXT_Header");
    Node* children = page.child("Children");
    Node* place = content ? content->child("SpecializedLayoutParams") : nullptr;
    if (!blade || !header || !children || !place || !place->child("rows") || !content->child("Children"))
        return fail(error, "Game's subscreen is not built as expected (the sheet)");
    // Settings' own colours and picture over the whole screen, in place of the dark blade.
    set_visible(*blade, false);
    set_text_of(*header, "Style", "MENU_SUBHEADER");
    if (Node* place_of = header->child("LayoutParams")) {
        place_of->children.insert(place_of->children.begin(), value_double("topMargin", -5));
        place_of->children.insert(place_of->children.begin(), value_double("leftMargin", -8));
    }
    // Settings' places: the header on top, a heading over the list.
    *place->child("rows") = make("rows", {track(46), track(316), track(113), track(0), track(120), track(56)});
    if (place->child("columns")) *place->child("columns") = make("columns", {track(64), track(0), track(48)});
    if (Node* build = rbf::find_named(page, "GRD_Build_Number")) set_visible(*build, false);
    if (Node* counter = rbf::find_named(page, "PRE_Item_Counter_Narration")) {
        set_visible(*counter, true);
        if (Node* size = counter->child("LayoutParams")) size->children.insert(size->children.begin(), value_double("topMargin", 56));
    }
    if (!sheet.heading.empty()) {
        Box box;
        box.v = "TOP";
        content->child("Children")->children.push_back(text("TXT_Heading", sheet.heading, "MENU_SUBHEADER", box, cell(2, 1)));
    }
    for (size_t n = 0; n < sheet.groups.size(); ++n) {
        Node* entry = rbf::find_named(page, "PREFAB_List_Item_Vimp_" + std::to_string(n));
        Node* label = entry ? rbf::find_named(*entry, "TXT_Label") : nullptr;
        Node* row = label ? rbf::parent_of(*entry, label) : nullptr;
        if (!row) return fail(error, "a sheet's entry is not built as expected");
        if (Node* body = rbf::find_named(*entry, "backgroundBodyStyle"))
            if (Node* style = body->child("StyleConversion")) set_text_of(*style, "SourceID", "common_controls+list_item_background");
        row->children.push_back(ring());
        if (Node* behaviors = entry->child("BehaviorSet") ? entry->child("BehaviorSet")->child("Behaviors") : nullptr)
            behaviors->children.push_back(make_typed(
                "Item", "uiBehaviorStyledState",
                {element("Name", "radioToggleBackgroundStyle"),
                 make("StyleConversion", {element("SourceID", "common_controls+radio_button_background")}),
                 make("Context", {element("PathType", "PATH_LOCAL"),
                                  element("Path", "GRD_List_Item_Content.CIR_Radio_Button.CIR_ButtonBG")})}));
        // Selecting does nothing, so no hint for it; the height of a row of Settings.
        if (Node* select = rbf::find_named(*entry, "selectable")) select->children.push_back(value_bool("HintVisible", false));
        if (Node* size = entry->child("LayoutParams"))
            for (Node& c : size->children)
                if (c.kind == Node::Kind::Value && c.name == "height") c = value_double("height", 137);
    }
    std::vector<Node> sides;
    for (size_t n = 0; n < sheet.groups.size(); ++n) sides.push_back(side("@.SCRN_PauseMenu.Children." + name, name, sheet.groups[n], n));
    Box area, view;
    area.width = 2680, area.height = 1700, area.top = 377, area.h = "LEFT", area.v = "TOP";
    view.width = 2730, view.height = 2160, view.h = "RIGHT", view.v = "TOP";
    Node panel = make_typed("Item", "rage__fwuiPanel", {params(area), element("Name", "PAN_Sides"), make("Children", std::move(sides))});
    Node right = make_typed("Item", "rage__fwuiViewbox",
                            {params(view),
                             make_typed("SpecializedLayoutParams", "rage__ViewboxParams", {element("stretchType", "STRETCH_TYPE_DYNAMIC")}),
                             element("Name", "VB_Sides"), make("Children", {std::move(panel)})});
    Node back = make_typed("Item", "UIRectangle", {params({}), stretch(), element("Style", "DUSTY_NEON_RIGHT_TOP_GRADIENT"),
                                                   element("Name", "RECT_Background_Gradient")});
    Node art = make_typed("Item", "UIImage", {stretch(), element("Style", "MENU_BACKGROUND_GENERAL_ART_9"),
                                              element("Name", "IMG_Background_Art")});
    children = page.child("Children");
    children->children.insert(children->children.begin(), std::move(art));
    children->children.insert(children->children.begin(), std::move(back));
    children->children.push_back(std::move(right));
    return true;
}
}  // namespace pause_sheet
