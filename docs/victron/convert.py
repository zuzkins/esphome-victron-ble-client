# /// script
# requires-python = ">=3.12"
# dependencies = ["beautifulsoup4==4.14.3", "markdownify==1.2.2", "pdfplumber==0.11.8"]
# ///
"""Download Victron reference documents and convert them to searchable Markdown.

Run `uv run docs/victron/convert.py` from the repository root. Existing originals are reused.
Pass --download to fetch them again. Each conversion fails if any word of the source is lost.
"""

import argparse
import hashlib
import re
import sys
import urllib.request
from bisect import bisect_right
from collections import Counter
from pathlib import Path
from urllib.parse import urljoin

import pdfplumber
from bs4 import BeautifulSoup
from markdownify import markdownify

HERE = Path(__file__).resolve().parent
ORIGINALS = HERE / "originals"
VICTRON = "https://www.victronenergy.com"
SOURCES = {
    "reg-info.pdf": (
        "VE.Direct and BLE register list",
        "https://communityarchive.victronenergy.com/storage/attachments/reg-info.pdf",
    ),
    "BlueSolar-HEX-protocol.pdf": (
        "BlueSolar and SmartSolar MPPT HEX protocol",
        f"{VICTRON}/upload/documents/BlueSolar-HEX-protocol.pdf",
    ),
    "Orion-XS-HEX-protocol.pdf": (
        "Orion XS HEX protocol",
        f"{VICTRON}/upload/documents/Orion-XS-HEX-protocol.pdf",
    ),
    "stored-trends-instant-readout.html": (
        "VictronConnect stored trends and instant readout",
        f"{VICTRON}/media/pg/VictronConnect_app/en/stored-trends---instant-readout.html",
    ),
}


def download(name, url):
    request = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(request, timeout=60) as response:
        data = response.read()
    if not data.lstrip().lower().startswith((b"%pdf-", b"<!doctype html", b"<html")):
        raise ValueError(f"{url} returned neither a PDF nor an HTML page")
    ORIGINALS.mkdir(exist_ok=True)
    (ORIGINALS / name).write_bytes(data)


def table_markdown(rows, header):
    width = max(map(len, rows))
    rows = [[cell.replace("|", "\\|") for cell in row] + [""] * (width - len(row)) for row in rows]
    if not header:
        rows.insert(0, [""] * width)
    rows.insert(1, ["---"] * width)
    return "\n".join("| " + " | ".join(row) + " |" for row in rows)


# PDF layout. Table text is blue, rules are thin blue bars, and shaded bars mark cell edges.


def is_blue(color):
    return bool(color) and len(color) == 3 and color[2] - color[0] > 0.2 and color[2] < 0.9


def join(words):
    """Join words, without a space where only the color or font changes."""
    text = ""
    for previous, word in zip([None, *words], words, strict=False):
        gap = word["x0"] - previous["x1"] if previous else 0
        same_line = previous and abs(word["bottom"] - previous["bottom"]) < 3
        text += word["text"] if not text or (same_line and gap < 1) else " " + word["text"]
    return text


def text_lines(page):
    """Return lines as dictionaries. Words stay separate so that tables can be split later."""
    words = page.extract_words(
        x_tolerance=1.5,
        y_tolerance=2,
        keep_blank_chars=False,
        extra_attrs=["fontname", "size", "non_stroking_color"],
    )
    lines = []
    for word in sorted(words, key=lambda w: (w["bottom"], w["x0"])):
        if lines and abs(lines[-1]["bottom"] - word["bottom"]) < 3:
            lines[-1]["words"].append(word)
        else:
            lines.append({"bottom": word["bottom"], "words": [word]})
    for line in lines:
        line["words"].sort(key=lambda w: w["x0"])
        line["top"] = min(w["top"] for w in line["words"])
        line["text"] = join(line["words"])
    return lines


def table_areas(page):
    """Group the horizontal rules into (top, bottom, header_bottom) table areas."""
    rules = {}
    for rect in page.rects:
        if rect["height"] < 1.5 and is_rule(rect["non_stroking_color"]):
            key = next((y for y in rules if abs(y - rect["top"]) < 2), rect["top"])
            left, right = rules.get(key, (rect["x0"], rect["x1"]))
            rules[key] = (min(left, rect["x0"]), max(right, rect["x1"]))
    rules = {y: span for y, span in rules.items() if span[1] - span[0] > 100}
    blue = [w for w in page.extract_words(extra_attrs=["non_stroking_color"])]
    blue = [w for w in blue if is_blue(w["non_stroking_color"])]
    black = [
        line for line in text_lines(page) if not is_blue(line["words"][0]["non_stroking_color"])
    ]
    areas = []
    for y in sorted(rules):
        # Rules belong to one table as long as only table text lies between them.
        between = areas and any(areas[-1][-1] < b["top"] + 4 and b["bottom"] < y + 4 for b in black)
        inside = areas and any(areas[-1][-1] < w["top"] + 4 < y + 4 for w in blue)
        if areas and inside and not between:
            areas[-1].append(y)
        else:
            areas.append([y])
    result = []
    for area in areas:
        if len(area) > 1:
            result.append((area[0], area[-1], area[1] if len(area) > 2 else None))
    return result


def is_rule(color):
    return bool(color) and len(color) == 3 and color[2] - color[0] > 0.3


def column_starts(lines):
    """Find left edges shared by the text segments of a table."""
    starts = Counter()
    for line in lines:
        previous = None
        for word in line["words"]:
            if previous is None or word["x0"] - previous["x1"] > 7:
                near = next((x for x in starts if abs(x - word["x0"]) < 4), word["x0"])
                starts[near] += 1
            previous = word
    header = [w["x0"] for w in lines[0]["words"]]
    return sorted(x for x, n in starts.items() if n > 1 or any(abs(x - h) < 4 for h in header))


def table_rows(page, lines, area):
    top, bottom, header_bottom = area
    starts = column_starts(lines)
    shades = [
        r
        for r in page.rects
        if r["height"] > 5 and top - 2 < r["top"] and r["bottom"] < bottom + 2 and r["width"] > 5
    ]
    # Text backgrounds nest inside cell backgrounds. Only the outer rectangles mark cells.
    cells = [r for r in shades if not any(contains(o, r) for o in shades if o is not r)]
    base = [top, bottom] + ([header_bottom] if header_bottom else [])

    def edges(x):
        found = sorted(
            base + [y for r in cells if r["x0"] - 2 < x < r["x1"] for y in (r["top"], r["bottom"])]
        )
        return [y for i, y in enumerate(found) if not i or y - found[i - 1] > 3]

    by_column = [edges(x) for x in starts]
    grid = sorted({round(y, 1) for column in by_column for y in column})
    grid = [y for i, y in enumerate(grid) if not i or y - grid[i - 1] > 3]
    rows = [[[] for _ in starts] for _ in grid]
    for line in lines:
        previous = None
        for word in line["words"]:
            # A narrow gap means that the text continues, possibly across merged columns.
            if previous is None or word["x0"] - previous["x1"] > 7:
                column = max(bisect_right(starts, word["x0"] + 4) - 1, 0)
            previous = word
            middle = (word["top"] + word["bottom"]) / 2
            # Put vertically centred text on the first row of its merged cell.
            cell_top = max((y for y in by_column[column] if y <= middle), default=top)
            row = max(bisect_right(grid, cell_top + 3) - 1, 0)
            rows[row][column].append(word)
    rows = [row for row in rows if any(row)]
    if not any(rows[0][-1:]):
        rows = [part for row in rows for part in split_fields(row)]
    return starts, [[join(cell) for cell in row] for row in rows]


def split_fields(row):
    """Split a row whose last, untitled column holds one field description per line."""
    bottoms = sorted({round(w["bottom"]) for w in row[-1]})
    bottoms = [y for i, y in enumerate(bottoms) if not i or y - bottoms[i - 1] > 3]
    if len(bottoms) < 2:
        return [row]
    parts = [[[] for _ in row] for _ in bottoms]
    for column, cell in enumerate(row):
        for word in cell:
            near = min(range(len(bottoms)), key=lambda i: abs(bottoms[i] - word["bottom"]))
            parts[near if column >= len(row) - 2 else 0][column].append(word)
    return parts


def contains(outer, inner):
    same = all(abs(outer[k] - inner[k]) < 0.1 for k in ("x0", "x1", "top", "bottom"))
    return not same and (
        outer["x0"] <= inner["x0"] + 0.5
        and outer["x1"] >= inner["x1"] - 0.5
        and outer["top"] <= inner["top"] + 0.5
        and outer["bottom"] >= inner["bottom"] - 0.5
    )


def split_boxes(page, lines):
    """Reorder text in bordered two-column boxes so that the left column comes first."""
    borders = [r for r in page.rects if r["width"] < 1.5 and r["height"] > 100]
    borders = sorted(borders, key=lambda r: r["x0"])
    if len(borders) != 3:
        return lines
    left, middle, _ = borders
    before, columns, after = [], ([], []), []
    for line in lines:
        if line["bottom"] < left["top"] + 3:
            before.append(line)
        elif line["top"] > left["bottom"] - 3:
            after.append(line)
        else:
            for side in (0, 1):
                words = [w for w in line["words"] if (w["x0"] > middle["x0"]) == bool(side)]
                if words:
                    columns[side].append(line | {"words": words, "text": join(words), "box": True})
    return before + columns[0] + columns[1] + after


def heading_level(line):
    first = line["words"][0]
    fonts = [w["fontname"] for w in line["words"]]
    if first["size"] > 17 and all("Bold" in f for f in fonts):
        return 2
    if first["size"] > 15:
        return 3
    if all("Bold" in f for f in fonts) and len(line["text"]) < 100 and line["text"][0] != ":":
        return 4
    return 0


def pdf_blocks(pdf):
    """Yield ("heading" | "text" | "table", payload) blocks in reading order."""
    blocks = []
    for page in pdf.pages:
        lines = split_boxes(page, text_lines(page))
        areas = table_areas(page)
        used = set()
        first_on_page = True
        previous = None
        for line in lines:
            middle = (line["top"] + line["bottom"]) / 2
            index = next((i for i, a in enumerate(areas) if a[0] - 1 < middle < a[1] + 1), None)
            if index is not None:
                previous = None
                if index in used:
                    continue
                used.add(index)
                area = areas[index]
                inside = [
                    item
                    for item in lines
                    if area[0] - 1 < (item["top"] + item["bottom"]) / 2 < area[1] + 1
                ]
                starts, rows = table_rows(page, inside, area)
                last = blocks[-1] if blocks else None
                if (
                    first_on_page
                    and last
                    and last[0] == "table"
                    and same_table(last[1], starts, rows)
                ):
                    skip = rows[0] == last[1]["rows"][0]
                    if skip:
                        last[1]["repeated"].extend(rows[0])
                    last[1]["rows"].extend(rows[skip:])
                else:
                    table = {"starts": starts, "rows": rows, "header": area[2] is not None}
                    blocks.append(("table", table | {"repeated": []}))
                first_on_page = False
                continue
            first_on_page = False
            contents = re.fullmatch(r"(.+?) _{5,} ?(\d+)", line["text"])
            if contents:
                blocks.append(("text", [f"{contents[1]} (page {contents[2]})"]))
                previous = None
                continue
            level = heading_level(line)
            if level:
                blocks.append(("heading", (level, line["text"])))
                previous = None
                continue
            gap = line["top"] - previous["bottom"] if previous else None
            new_item = re.match(r"(Note( \d+)?:|\d\d-\d\d-\d{4}|:|- )", line["text"])
            if gap is not None and gap < 6 and not new_item and "box" not in line:
                blocks[-1][1].append(line["text"])
            else:
                blocks.append(("text", [line["text"]]))
            previous = line
    return blocks


def same_table(last, starts, rows):
    if rows[0] == last["rows"][0]:
        return True
    return len(starts) == len(last["starts"]) and all(
        abs(a - b) < 6 for a, b in zip(starts, last["starts"], strict=True)
    )


def convert_pdf(path):
    with pdfplumber.open(path) as pdf:
        source = "\n".join(line["text"] for page in pdf.pages for line in text_lines(page))
        if not any(page.rects for page in pdf.pages):
            return register_list(source), source, ""
        parts, repeated = [], []
        for kind, value in pdf_blocks(pdf):
            if kind == "heading":
                parts.append(f"{'#' * value[0]} {value[1]}")
            elif kind == "table":
                parts.append(table_markdown(value["rows"], value["header"]))
                repeated.extend(value["repeated"])
            else:
                parts.append(re.sub(r"([<>*])", r"\\\1", " ".join(value)))
        return "\n\n".join(parts), source, " ".join(repeated)


def register_list(source):
    rows = [["Register", "Name", "Type"]]
    for line in source.splitlines():
        register, name, *kind = line.split()
        if not re.fullmatch(r"0x[0-9A-Fa-f]{4}", register) or not name.startswith("VE_REG_"):
            raise ValueError(f"Unexpected register row: {line}")
        rows.append(["0x" + register[2:].upper(), name, " ".join(kind)])
    return table_markdown(rows, True)


def convert_html(path, url):
    page = BeautifulSoup(path.read_bytes(), "html.parser")
    content = page.select_one("#topic-content")
    source = content.get_text(" ")
    for image in content.select("img"):
        image["src"] = urljoin(url, image["src"])
    for link in content.select("a[href]"):
        link["href"] = urljoin(url, link["href"])
    # Tables without rules only position text next to screenshots.
    for table in content.select("table.rules-none, table.image-viewport"):
        for tag in table.find_all(["colgroup", "col"]):
            tag.decompose()
        for tag in [table, *table.find_all(["thead", "tbody", "tr", "td", "th"])]:
            if tag.find_parent("table") in (None, table) or tag is table:
                tag.name = "div"
    markdown = markdownify(str(content), heading_style="ATX", bullets="-", sup_symbol="^")
    markdown = "\n".join(line.rstrip() for line in markdown.splitlines())
    return re.sub(r"\n{3,}", "\n\n", markdown).strip(), source, ""


def check_words(name, source, markdown):
    def words(text):
        return Counter(re.findall(r"[^\W_]+", text.lower()))

    missing = words(source) - words(markdown)
    if missing:
        raise ValueError(f"{name}: words lost in conversion: {dict(missing.most_common(20))}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--download", action="store_true", help="fetch the originals again")
    args = parser.parse_args()
    for name, (title, url) in SOURCES.items():
        path = ORIGINALS / name
        if args.download or not path.exists():
            download(name, url)
        converted = convert_pdf(path) if path.suffix == ".pdf" else convert_html(path, url)
        markdown, source, repeated = converted
        # Headers repeated after a page break are dropped on purpose.
        check_words(name, source, f"{markdown} {repeated}")
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        header = (
            f"<!-- Generated by convert.py. Do not edit. SHA-256 of the original: {digest} -->\n\n"
            f"# {title}\n\nSource: [{name}]({url})\n\n"
        )
        target = path.with_suffix(".md").name
        (HERE / target).write_text(header + markdown + "\n", encoding="utf-8", newline="\n")
        print(f"{target}: {len(markdown.splitlines())} lines")


if __name__ == "__main__":
    sys.exit(main())
