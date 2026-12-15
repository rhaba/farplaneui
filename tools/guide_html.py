"""Install guide (Markdown) -> the HTML fragment the Farplane portal shows under its download box.

    python tools/guide_html.py <guide.md> <out.html> [source label]

Standard library only. Handles what the guide uses: ## / ### headings (with GitHub-style ids, so the guide's
own #links work), paragraphs, **bold**, `code`, [links](url), <autolinks>, tables (wrapped in
<div class="guide-table"> for the portal's scrolling), ordered / bulleted lists with nested bullets,
> quotes, ``` code blocks and --- rules. The title (#), the **Download:** line and the Contents list are left
out: the portal draws its own title, download box and menu.
"""
import html
import re
import sys


def slug(text):
    t = re.sub(r"<[^>]+>", "", text).lower()
    t = re.sub(r"[^\w\- ]", "", t)
    return t.strip().replace(" ", "-")


def inline(text):
    keep = []

    def stash(s):
        keep.append(s)
        return "\x00%d\x00" % (len(keep) - 1)

    text = re.sub(r"`([^`]+)`", lambda m: stash("<code>%s</code>" % html.escape(m.group(1), quote=False)), text)
    text = re.sub(r"<(https?://[^>\s]+)>", lambda m: stash('<a href="%s">%s</a>' % (html.escape(m.group(1)), html.escape(m.group(1), quote=False))), text)
    text = html.escape(text, quote=False)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*])", r"<em>\1</em>", text)
    text = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", lambda m: '<a href="%s">%s</a>' % (m.group(2), m.group(1)), text)
    return re.sub(r"\x00(\d+)\x00", lambda m: keep[int(m.group(1))], text)


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def convert(md):
    lines = md.replace("\r\n", "\n").split("\n")
    out = []
    i = 0
    n = len(lines)

    def blank(k):
        return k >= n or not lines[k].strip()

    while i < n:
        line = lines[i]
        s = line.strip()
        if not s:
            i += 1
            continue
        if s.startswith("# "):  # the title: the portal has its own
            i += 1
            continue
        if s.startswith("**Download:**"):
            i += 1
            continue
        if s.lower() == "## contents":  # the portal builds its menu from the headings
            i += 1
            while i < n and lines[i].strip() != "---":
                i += 1
            i += 1
            continue
        if s == "---":
            out.append("<hr />")
            i += 1
            continue
        m = re.match(r"^(#{2,4})\s+(.*)$", s)
        if m:
            level = len(m.group(1))
            body = inline(m.group(2))
            out.append('<h%d id="%s">%s</h%d>' % (level, slug(body), body, level))
            i += 1
            continue
        if s.startswith("```"):
            i += 1
            code = []
            while i < n and not lines[i].strip().startswith("```"):
                code.append(lines[i])
                i += 1
            i += 1
            out.append("<pre><code>%s\n</code></pre>" % html.escape("\n".join(code), quote=False))
            continue
        if s.startswith("|"):
            rows = []
            while i < n and lines[i].strip().startswith("|"):
                rows.append(lines[i])
                i += 1
            head = cells(rows[0])
            body = [cells(r) for r in rows[2:]] if len(rows) > 1 and re.match(r"^\|?\s*:?-", rows[1].strip()) else [cells(r) for r in rows[1:]]
            out.append('<div class="guide-table"><table>')
            out.append("<thead>\n<tr>")
            out.extend("<th>%s</th>" % inline(c) for c in head)
            out.append("</tr>\n</thead>\n<tbody>")
            for r in body:
                out.append("<tr>")
                out.extend("<td>%s</td>" % inline(c) for c in r)
                out.append("</tr>")
            out.append("</tbody>\n</table></div>")
            continue
        if s.startswith(">"):
            quote = []
            while i < n and lines[i].strip().startswith(">"):
                quote.append(lines[i].strip()[1:].strip())
                i += 1
            out.append("<blockquote>\n<p>%s</p>\n</blockquote>" % inline("\n".join(quote)))
            continue
        lm = re.match(r"^(\d+\.|-)\s+(.*)$", s)
        if lm and not line.startswith(" "):
            ordered = lm.group(1) != "-"
            tag = "ol" if ordered else "ul"
            items = []  # [text lines, nested bullets]
            while i < n:
                cur = lines[i]
                cs = cur.strip()
                top = re.match(r"^(\d+\.|-)\s+(.*)$", cur)
                sub = re.match(r"^\s{2,}-\s+(.*)$", cur)
                if top and ((top.group(1) != "-") == ordered):
                    items.append([[top.group(2)], []])
                elif sub and items:
                    items[-1][1].append(sub.group(1))
                elif cs and cur.startswith(" ") and items:  # a wrapped line of the item (or of its last bullet)
                    if items[-1][1]:
                        items[-1][1][-1] += " " + cs
                    else:
                        items[-1][0].append(cs)
                elif not cs and not blank(i + 1) and (lines[i + 1].startswith(" ") or re.match(r"^(\d+\.|-)\s", lines[i + 1])):
                    pass  # a blank line inside the list
                else:
                    break
                i += 1
            out.append("<%s>" % tag)
            for text, subs in items:
                li = inline("\n".join(text))
                if subs:
                    li += "\n<ul>\n%s\n</ul>\n" % "\n".join("<li>%s</li>" % inline(x) for x in subs)
                out.append("<li>%s</li>" % li)
            out.append("</%s>" % tag)
            continue
        para = []
        while i < n and lines[i].strip() and not re.match(r"^(#{1,4}\s|```|\||>|---$|(\d+\.|-)\s)", lines[i].strip()):
            para.append(lines[i].strip())
            i += 1
        if not para:  # a line no rule above took: keep it as a paragraph rather than loop
            para.append(s)
            i += 1
        out.append("<p>%s</p>" % inline("\n".join(para)))
    return "\n".join(out) + "\n"


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    label = sys.argv[3] if len(sys.argv) > 3 else src
    with open(src, encoding="utf-8") as f:
        body = convert(f.read())
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        f.write("<!-- Generated from FarplaneUI-Install-Guide.md (ffxi-farplaneui-cmake %s) by tools/guide_html.py. Edit the markdown and regenerate. -->\n" % label)
        f.write(body)
    print("%s -> %s (%d lines)" % (src, dst, body.count("\n")))


if __name__ == "__main__":
    main()
