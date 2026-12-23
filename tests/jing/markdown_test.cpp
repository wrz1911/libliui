#include "libliui/ui/markdown.hpp"

#include <cstdio>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void jing_render(libliui::ui::DocumentBuilder &builder,
                 std::string_view text, float indent = 0.0f,
                 float after = 8.0f) {
    libliui::ui::markdown::Options options;
    options.indent = indent;
    options.after = after;
    options.code_copy_link = [](std::size_t index) {
        return std::string("jing-copy-code:") + std::to_string(index);
    };
    libliui::ui::markdown::render(builder, text, options);
}

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL markdown: %s\n", message);
    }
}

const libliui_core_image *LIBLIUI_CALL test_image_resolve(
    libliui_core_canvas *canvas, const libliui_ui_document_image *image,
    std::uint32_t *width, std::uint32_t *height, void *userdata) {
    (void)canvas;
    (void)image;
    if (width != nullptr) *width = 64;
    if (height != nullptr) *height = 32;
    if (userdata != nullptr) {
        ++*static_cast<int *>(userdata);
    }
    return nullptr;
}

std::string paragraph_text(
    const libliui::ui::DocumentBuilder &builder, std::size_t block) {
    const auto &paragraph = builder.paragraphs()[block];
    std::string text;
    for (std::size_t i = 0; i < paragraph.run_count; ++i) {
        text.append(builder.runs()[paragraph.run + i].text);
    }
    return text;
}

} // namespace

int main() {
    using libliui::ui::DocumentBuilder;
    using libliui::ui::TextRole;
    using libliui::ui::ThemeColor;

    {
        // Headings map to title/heading/lead roles and are bold.
        DocumentBuilder builder;
        jing_render(builder, "# One\n\n## Two\n\n### Three\n",
                               0.0f, 8.0f);
        check(builder.paragraph_count() == 3, "three heading blocks");
        const auto &p0 = builder.paragraphs()[0];
        check(p0.run_count == 1 && builder.runs()[p0.run].role == TextRole::title &&
                  builder.runs()[p0.run].bold &&
                  builder.runs()[p0.run].text == "One",
              "h1 is a bold title");
        const auto &p1 = builder.paragraphs()[1];
        check(builder.runs()[p1.run].role == TextRole::heading &&
                  builder.runs()[p1.run].text == "Two",
              "h2 is a heading");
        const auto &p2 = builder.paragraphs()[2];
        check(builder.runs()[p2.run].role == TextRole::lead &&
                  builder.runs()[p2.run].text == "Three",
              "h3 is a lead");
    }

    {
        // Inline bold, code and links become styled runs.
        DocumentBuilder builder;
        jing_render(
            builder,
            "Hello **bold** and `code` and [link](https://example.test).\n",
            0.0f, 8.0f);
        check(builder.paragraph_count() == 1, "inline paragraph block");
        const auto &paragraph = builder.paragraphs()[0];
        const auto &runs = builder.runs();
        bool saw_bold = false;
        bool saw_code = false;
        bool saw_link = false;
        std::string text;
        for (std::size_t i = 0; i < paragraph.run_count; ++i) {
            const auto &run = runs[paragraph.run + i];
            text.append(run.text);
            if (run.text == "bold" && run.bold) {
                saw_bold = true;
            }
            if (run.text == "code" && run.mono && run.inline_code) {
                saw_code = true;
            }
            if (run.text == "link" && run.underline &&
                run.link == "https://example.test" &&
                run.color == ThemeColor::accent) {
                saw_link = true;
            }
        }
        check(saw_bold && saw_code && saw_link,
              "inline bold/code/link runs are styled");
        check(text == "Hello bold and code and link.",
              "inline markers are stripped from the text");
    }

    {
        DocumentBuilder builder;
        jing_render(builder, "Hello *italic* and _also_.\n");
        bool saw_italic = false;
        bool saw_underscore_italic = false;
        std::string text;
        const auto &paragraph = builder.paragraphs()[0];
        for (std::size_t i = 0; i < paragraph.run_count; ++i) {
            const auto &run = builder.runs()[paragraph.run + i];
            text.append(run.text);
            if (run.text == "italic" && run.italic) {
                saw_italic = true;
            }
            if (run.text == "also" && run.italic) {
                saw_underscore_italic = true;
            }
        }
        check(saw_italic && saw_underscore_italic,
              "inline *em* and _em_ runs are italic");
        check(text == "Hello italic and also.",
              "italic markers are stripped from the text");
    }

    {
        DocumentBuilder builder;
        jing_render(builder,
                    "Title\n=====\n\nSub\n---\n\n    indented\n");
        check(builder.paragraph_count() == 3, "setext headings and indented code");
        check(builder.runs()[builder.paragraphs()[0].run].role ==
                          TextRole::title &&
                  builder.runs()[builder.paragraphs()[0].run].bold &&
                  paragraph_text(builder, 0) == "Title",
              "setext h1 is a bold title");
        check(builder.runs()[builder.paragraphs()[1].run].role ==
                          TextRole::heading &&
                  paragraph_text(builder, 1) == "Sub",
              "setext h2 is a heading");
        check(builder.paragraphs()[2].style ==
                          LIBLIUI_UI_DOCUMENT_BLOCK_CODE &&
                  builder.runs()[builder.paragraphs()[2].run].mono &&
                  paragraph_text(builder, 2) == "indented",
              "indented code becomes a mono code block");
    }

    {
        DocumentBuilder builder;
        jing_render(builder, "a \\*b\\* &amp; &#65;\n");
        check(paragraph_text(builder, 0) == "a *b* & A",
              "escapes and HTML entities are decoded");
    }

    {
        DocumentBuilder builder;
        jing_render(builder,
                    "[reference][id]\n\n[id]: https://example.test\n");
        const auto &run = builder.runs()[builder.paragraphs()[0].run];
        check(paragraph_text(builder, 0) == "reference" &&
                  run.underline &&
                  run.link == "https://example.test",
              "reference links resolve to a link run");
    }

    {
        DocumentBuilder builder;
        jing_render(builder, "![alt](https://img.example/a.png)\n");
        const auto &run = builder.runs()[builder.paragraphs()[0].run];
        check(paragraph_text(builder, 0) == "alt" &&
                  run.link == "https://img.example/a.png",
              "images fall back to alt text with a link");
    }

    {
        DocumentBuilder builder;
        libliui::ui::markdown::Options options;
        options.flags = LIBLIUI_UI_MARKDOWN_IMAGES;
        options.image_resolve = &test_image_resolve;
        int resolve_calls = 0;
        options.image_userdata = &resolve_calls;
        libliui::ui::markdown::render(
            builder, "before ![alt](asset.png) after\n", options);
        check(builder.paragraph_count() == 3,
              "enabled image splits preceding/image/following blocks");
        if (builder.paragraph_count() == 3) {
            check(paragraph_text(builder, 0) == "before " &&
                      paragraph_text(builder, 2) == " after",
                  "image preserves surrounding paragraph text");
            const auto &paragraph = builder.paragraphs()[1];
            check(paragraph.style == LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE &&
                      paragraph.image != nullptr,
                  "image becomes a structured Document block");
            if (paragraph.image != nullptr) {
                const auto &image = *paragraph.image;
                check(std::string_view(image.source, image.source_length) ==
                              "asset.png" &&
                          std::string_view(image.alt, image.alt_length) ==
                              "alt" &&
                          std::string_view(image.link, image.link_length) ==
                              "asset.png" &&
                          image.resolve == &test_image_resolve &&
                          image.userdata == &resolve_calls,
                      "DocumentBuilder owns image source/alt/link and resolver");
            }
        }
    }

    {
        DocumentBuilder builder;
        jing_render(builder,
                    "<https://example.test> and www.example.test\n");
        bool saw_absolute = false;
        bool saw_www = false;
        const auto &p = builder.paragraphs()[0];
        for (std::uint32_t i = 0; i < p.run_count; ++i) {
            const auto &run = builder.runs()[p.run + i];
            if (run.text == "https://example.test" &&
                run.link == "https://example.test") {
                saw_absolute = true;
            }
            if (run.text == "www.example.test" &&
                run.link == "http://www.example.test") {
                saw_www = true;
            }
        }
        check(saw_absolute && saw_www,
              "explicit and GFM permissive autolinks are links");
    }

    {
        DocumentBuilder builder;
        jing_render(builder, "- [ ] todo\n- [x] done\n\n~~removed~~\n");
        check(builder.paragraph_count() == 3 &&
                  paragraph_text(builder, 0) == "☐ todo" &&
                  paragraph_text(builder, 1) == "☑ done",
              "task list items get read-only glyph prefixes");
        check(builder.runs()[builder.paragraphs()[2].run].strikethrough &&
                  paragraph_text(builder, 2) == "removed",
              "GFM strikethrough becomes a run flag");
    }

    {
        DocumentBuilder builder;
        jing_render(builder,
                    "| a | b |\n|:--|--:|\n| xxxx | y |\n");
        check(builder.paragraph_count() == 1,
              "GFM table is one structured block");
        const auto &paragraph = builder.paragraphs()[0];
        check(paragraph.run_count == 0 &&
                  paragraph.style == LIBLIUI_UI_DOCUMENT_BLOCK_TABLE &&
                  paragraph.table != nullptr,
              "GFM table carries a DocumentTable descriptor");
        if (paragraph.table != nullptr) {
            const auto &table = *paragraph.table;
            check(table.row_count == 2 && table.column_count == 2 &&
                      table.cell_alignments != nullptr &&
                      table.cell_alignments[0] ==
                          LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT &&
                      table.cell_alignments[1] ==
                          LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT,
                  "GFM table preserves row/column counts and alignment");
            const auto &header = table.cells[0].blocks[0].runs[0];
            const auto &body = table.cells[2].blocks[0].runs[0];
            check((header.flags & LIBLIUI_UI_DOCUMENT_RUN_BOLD) != 0 &&
                  (header.flags & LIBLIUI_UI_DOCUMENT_RUN_MONO) == 0 &&
                  std::string_view(header.utf8, header.utf8_length) == "a" &&
                  std::string_view(body.utf8, body.utf8_length) == "xxxx" &&
                  (body.flags & LIBLIUI_UI_DOCUMENT_RUN_MONO) == 0,
                  "table headers are bold and cells are not fake mono rows");
        }
    }

    {
        DocumentBuilder builder;
        jing_render(builder, "<b>literal</b>\n");
        check(paragraph_text(builder, 0) == "<b>literal</b>",
              "raw HTML remains literal text");
    }

    {
        DocumentBuilder builder;
        libliui::ui::markdown::Options options;
        options.flags = LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY;
        libliui::ui::markdown::render(builder, "~~literal~~\n", options);
        check(paragraph_text(builder, 0) == "~~literal~~",
              "commonmark-only disables GFM strikethrough");
    }

    {
        const std::string extended =
            "Text[^note].\n\n[^note]: definition\n\n> [!NOTE]\n> Read **this**.\n";
        DocumentBuilder defaults;
        libliui::ui::markdown::render(defaults, extended);
        check(!defaults.empty() &&
                  paragraph_text(defaults, 0).find("[1]") ==
                      std::string::npos,
              "default dialect does not expand numbered footnote references");

        DocumentBuilder builder;
        libliui::ui::markdown::Options options;
        options.flags = LIBLIUI_UI_MARKDOWN_FOOTNOTES |
                        LIBLIUI_UI_MARKDOWN_ADMONITIONS;
        libliui::ui::markdown::render(builder, extended, options);
        check(builder.paragraph_count() == 3,
              "enabled footnote/admonition produce three blocks");
        if (builder.paragraph_count() == 3) {
            check(paragraph_text(builder, 0) == "Text[1]." &&
                      paragraph_text(builder, 2) == "[1] definition",
                  "footnote definition follows the admonition at document end");
            check(paragraph_text(builder, 1) == "[note] Read this." &&
                      builder.paragraphs()[1].style ==
                          LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE,
                  "admonition uses a labeled public quote block");
            bool bold_this = false;
            const auto &admonition = builder.paragraphs()[1];
            for (std::size_t i = 0; i < admonition.run_count; ++i) {
                const auto &run = builder.runs()[admonition.run + i];
                bold_this |= run.text == "this" && run.bold;
            }
            check(bold_this, "admonition preserves inline strong runs");
        }
    }

    {
        // Fenced code block: language label + CODE-styled mono block.
        DocumentBuilder builder;
        jing_render(
            builder, "before\n\n```cpp\nint x = 1;\nint y = 2;\n```\n\nafter\n",
            0.0f, 8.0f);
        check(builder.paragraph_count() == 4,
              "paragraph, label, code, paragraph");
        const auto &label = builder.paragraphs()[1];
        check(label.run_count == 2 &&
                  builder.runs()[label.run].role == TextRole::caption &&
                  builder.runs()[label.run].color == ThemeColor::text_dim &&
                  builder.runs()[label.run].text == "cpp" &&
                  builder.runs()[label.run + 1].text == "  复制" &&
                  builder.runs()[label.run + 1].link == "jing-copy-code:0" &&
                  builder.runs()[label.run + 1].underline,
              "code fence language label plus copy link");
        const auto &code = builder.paragraphs()[2];
        check(code.style == LIBLIUI_UI_DOCUMENT_BLOCK_CODE &&
                  code.pad_x > 0.0f && code.pad_y > 0.0f,
              "code block carries the CODE style and padding");
        check(paragraph_text(builder, 2) == "int x = 1;\nint y = 2;" &&
                  builder.runs()[code.run].mono &&
                  builder.runs()[code.run].text.find("```") ==
                      std::string_view::npos,
              "code block keeps lines and drops the fence lines");
    }

    {
        // Lists: bullet and ordered prefixes, indentation by nesting.
        DocumentBuilder builder;
        jing_render(builder,
                               "- alpha\n- beta\n  - nested\n\n1. one\n2. two\n",
                               0.0f, 8.0f);
        check(builder.paragraph_count() == 5, "five list items");
        check(paragraph_text(builder, 0) == "• alpha",
              "bullet item gets a bullet prefix");
        check(paragraph_text(builder, 2) == "• nested" &&
                  builder.paragraphs()[2].indent >
                      builder.paragraphs()[0].indent,
              "nested bullet is indented further");
        check(paragraph_text(builder, 3) == "1. one" &&
                  paragraph_text(builder, 4) == "2. two",
              "ordered list keeps its numbers");
    }

    {
        // Blockquote: QUOTE style, dim text, markers stripped.
        DocumentBuilder builder;
        jing_render(builder, "> quoted **text**\n> second\n",
                               0.0f, 8.0f);
        check(builder.paragraph_count() == 1, "quote is one block");
        const auto &quote = builder.paragraphs()[0];
        check(quote.style == LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE &&
                  quote.pad_y > 0.0f,
              "quote uses the QUOTE style");
        check(paragraph_text(builder, 0) == "quoted text\nsecond",
              "quote text keeps lines without '>'");
        check(builder.runs()[quote.run].color == ThemeColor::text_dim,
              "quote text is dim");
    }

    {
        // Horizontal rule: empty RULE block.
        DocumentBuilder builder;
        jing_render(builder, "above\n\n---\n\nbelow\n", 0.0f, 8.0f);
        check(builder.paragraph_count() == 3, "paragraph, rule, paragraph");
        const auto &rule = builder.paragraphs()[1];
        check(rule.run_count == 0 &&
                  rule.style == LIBLIUI_UI_DOCUMENT_BLOCK_RULE,
              "rule is an empty RULE block");
    }

    {
        // GFM table: one header row plus two body rows in structured cells.
        DocumentBuilder builder;
        jing_render(
            builder,
            "| name | value |\n|------|-------|\n| a    | 1     |\n| b    | 2     |\n",
            0.0f, 8.0f);
        check(builder.paragraph_count() == 1,
              "table header and body stay in one block");
        const auto &paragraph = builder.paragraphs()[0];
        check(paragraph.table != nullptr &&
                  paragraph.table->row_count == 3 &&
                  paragraph.table->column_count == 2,
              "table descriptor has one header and two body rows");
        if (paragraph.table != nullptr) {
            const auto &cell = paragraph.table->cells[3];
            check(cell.block_count == 1 &&
                      cell.blocks[0].run_count == 1 &&
                      std::string_view(cell.blocks[0].runs[0].utf8,
                                       cell.blocks[0].runs[0].utf8_length) ==
                          "1",
                  "table body cell text survives builder ownership");
        }
    }

    {
        // Unmatched markers stay literal; plain paragraphs join lines.
        DocumentBuilder builder;
        jing_render(builder, "first line\nsecond * star\n\n```\nunclosed\n",
                               0.0f, 8.0f);
        check(builder.paragraph_count() == 3,
              "paragraph, copy label and unclosed code");
        check(paragraph_text(builder, 0) == "first line\nsecond * star",
              "unmatched star stays literal and soft lines keep newlines");
        const auto &copy_label = builder.paragraphs()[1];
        check(copy_label.run_count == 1 &&
                  builder.runs()[copy_label.run].text == "复制" &&
                  builder.runs()[copy_label.run].link ==
                      "jing-copy-code:0",
              "unlabeled fence still gets a copy link");
        check(builder.paragraphs()[2].style ==
                      LIBLIUI_UI_DOCUMENT_BLOCK_CODE &&
                  paragraph_text(builder, 2) == "unclosed",
              "unclosed fence runs to the end of the text");
    }

    {
        // code_blocks() mirrors render() fence order for copy links.
        const std::string text =
            "intro\n\n```sh\necho a\n```\n\n```cpp\nint b;\n```\n";
        const std::vector<std::string> blocks =
            libliui::ui::markdown::code_blocks(text);
        check(blocks.size() == 2 && blocks[0] == "echo a" &&
                  blocks[1] == "int b;",
              "code_blocks returns fenced blocks in render order");
    }

    {
        // Public libliui UI API: no application-specific copy link by default.
        DocumentBuilder builder;
        libliui::ui::markdown::render(
            builder, "```cpp\nint x = 1;\n```\n");
        bool has_label = false;
        bool has_copy_link = false;
        for (std::size_t i = 0; i < builder.paragraph_count(); ++i) {
            const auto &p = builder.paragraphs()[i];
            for (std::size_t r = 0; r < p.run_count; ++r) {
                const auto &run = builder.runs()[p.run + r];
                if (run.text == "cpp") has_label = true;
                if (run.link.starts_with("jing-copy-code:")) {
                    has_copy_link = true;
                }
            }
        }
        check(has_label && !has_copy_link,
              "public markdown has language label without app copy links");
    }

    {
        // Public API still allows an application-specific copy link.
        DocumentBuilder builder;
        libliui::ui::markdown::Options options;
        options.code_copy_label = "Copy";
        options.code_copy_link = [](std::size_t index) {
            return std::string("app-copy:") + std::to_string(index);
        };
        libliui::ui::markdown::render(builder, "```\nx\n```\n", options);
        bool has_copy_link = false;
        bool has_label = false;
        for (std::size_t i = 0; i < builder.paragraph_count(); ++i) {
            const auto &p = builder.paragraphs()[i];
            for (std::size_t r = 0; r < p.run_count; ++r) {
                const auto &run = builder.runs()[p.run + r];
                if (run.text == "Copy") has_label = true;
                if (run.link == "app-copy:0") has_copy_link = true;
            }
        }
        check(has_copy_link && has_label,
              "public markdown supports custom copy links");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d markdown checks failed\n", failures);
        return 1;
    }
    std::printf("markdown tests passed\n");
    return 0;
}
