"""Writes the pages of the GitHub wiki from docs/, the help files and readme.MD: python tools/wiki.py <a clone of Termi-nous.wiki.git>

The wiki is a copy: edit those. .github/workflows/wiki.yml runs this when they change on main, and pushes the clone.
Stops if a link leads nowhere.
"""
import os
import posixpath
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = 'https://github.com/LukeBoland/Termi-nous'
ORDER = ['using', 'keyboard-shortcuts', 'settings', 'remote', 'passwords-and-logs', 'tools', 'ai-agents', 'agent-guide', 'plugins', 'plugin-api', 'development', 'features']


def read(path):
    with open(os.path.join(ROOT, path), encoding='utf-8-sig') as f:
        return f.read()


def headings(text):
    """Each heading's level, title and anchor."""
    seen, code = {}, False
    for line in text.split('\n'):
        if line.startswith('```'):
            code = not code
        m = re.match(r'(#+) (.*)', line)
        if code or not m:
            continue
        title = re.sub(r'\[([^]]*)\]\([^)]*\)', r'\1', m[2]).strip()
        slug = re.sub(r'[^\w\- ]', '', title.lower()).replace(' ', '-')  # as GitHub makes it
        n = seen[slug] = seen.get(slug, -1) + 1
        yield len(m[1]), title, slug + ('-%d' % n if n else '')


def with_index(text):
    """The page with an index of its headings at the top, in place of one written by hand."""
    first = re.search(r'^## ', text, re.M)
    if first:
        top = re.sub(r'(^- \[[^\n]*\]\(#[^)\s]+\)\n)+\n?', '', text[:first.start()], flags=re.M)
        text = top + text[first.start():]
    rows = ['%s- [%s](#%s)' % ('  ' * (level - 2), title, slug) for level, title, slug in headings(text) if level in (2, 3)]
    return '**On this page**\n\n%s\n\n%s' % ('\n'.join(rows), text) if rows else text


def main(out):
    if not os.path.isdir(os.path.join(out, '.git')):
        sys.exit(out + ' is not a clone of the wiki')
    if os.path.samefile(out, ROOT):  # its own .md files would be deleted
        sys.exit(out + ' is this repository, not a clone of its wiki')
    tracked = subprocess.run(['git', 'ls-files'], cwd=ROOT, capture_output=True, encoding='utf-8', check=True).stdout.split('\n')
    docs = ['docs/%s.md' % n for n in ORDER] + sorted(f for f in tracked if f.startswith('docs/plugins/'))
    helps = ['HELP.MD'] + sorted(f for f in tracked if re.fullmatch(r'plugins/\w+/HELP\.MD', f))
    missing = [f for f in tracked if f.startswith('docs/') and f.endswith('.md') and f not in docs]
    if missing:
        sys.exit('Add to ORDER: ' + ', '.join(missing))
    titles = {f: read(f).split('\n', 1)[0].lstrip('# ').strip() for f in docs + helps}
    # The wiki has no folders: a page's name is its title.
    names = {f: re.sub(r'[^\w-]+', '-', t.replace('&', 'and')).strip('-') for f, t in titles.items()}
    assert len({n.lower() for n in names.values()}) == len(names), 'two pages with one name'
    names['readme.MD'] = 'Home'

    # The headings there are to link to: in the wiki, a page's title isn't one.
    anchors = {f: {slug for _, _, slug in headings(read(f).split('\n', 1)[1])} for f in names}

    def convert(source, text):
        def link(m):
            path, _, heading = m[1].partition('#')
            if re.match(r'[a-z]+:', path):
                return m[0]
            target = posixpath.normpath(posixpath.join(posixpath.dirname(source), path)) if path else source
            if heading and target in anchors and heading not in anchors[target]:
                sys.exit('%s links to %s, but %s has no such heading below its title' % (source, m[1], target))
            if not path:
                return m[0]
            heading = '#' + heading if heading else ''
            if target in names:
                return '](%s/wiki/%s%s)' % (REPO, names[target], heading)
            if target.startswith('../') or not os.path.exists(os.path.join(ROOT, target)):
                sys.exit('%s links to %s, which is not there' % (source, m[1]))
            return '](%s/blob/main/%s%s)' % (REPO, target, heading)
        # Not in code, where it is an example. A code block's fences are at the start of a line.
        parts = re.split(r'(^```.*?^```|`[^`\n]+`)', text, flags=re.S | re.M)
        return ''.join(p if i % 2 else re.sub(r'\]\(([^)\s]+)\)', link, p) for i, p in enumerate(parts))

    def write(name, text):
        with open(os.path.join(out, name + '.md'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text.rstrip('\n') + '\n')

    for f in os.listdir(out):  # those still wanted are written again
        if f.endswith('.md'):
            os.remove(os.path.join(out, f))
    for f in ['readme.MD'] + docs + helps:
        body = read(f).split('\n', 1)[1].lstrip('\n')  # the wiki shows the title itself
        write(names[f], convert(f, with_index(body)))
    item = '- [%s](' + REPO + '/wiki/%s)'

    def plugin(f):  # with its help beside it
        return item % (titles[f], names[f]) + ' ([help](%s/wiki/%s))' % (REPO, names['plugins/%s/HELP.MD' % posixpath.basename(f)[:-3]])
    write('_Sidebar', '\n'.join(
        [item % ('Home', 'Home')] + [item % (titles[f], names[f]) for f in docs if not f.startswith('docs/plugins/')] +
        [item % ('Help on errors', names['HELP.MD'])] +
        ['', '**Plugins**', ''] + [plugin(f) for f in docs if f.startswith('docs/plugins/')]))
    write('_Footer', 'This wiki is a copy of [docs](%s/tree/main/docs) and the help files in the repository, and changes and pages made here are lost at its next update.' % REPO)
    print(len(names), 'pages')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
