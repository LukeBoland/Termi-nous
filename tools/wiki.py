"""Writes the pages of the GitHub wiki from docs/ and readme.MD: python tools/wiki.py <a clone of Termi-nous.wiki.git>

The wiki is a copy: edit docs/, run this, then commit and push the clone. Stops if a link leads nowhere.
"""
import os
import posixpath
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = 'https://github.com/LukeBoland/Termi-nous'
ORDER = ['using', 'keyboard-shortcuts', 'settings', 'remote', 'passwords-and-logs', 'tools', 'plugins', 'development', 'features']


def read(path):
    with open(os.path.join(ROOT, path), encoding='utf-8-sig') as f:
        return f.read()


def main(out):
    if not os.path.isdir(os.path.join(out, '.git')):
        sys.exit(out + ' is not a clone of the wiki')
    tracked = subprocess.run(['git', 'ls-files'], cwd=ROOT, capture_output=True, encoding='utf-8', check=True).stdout.split('\n')
    docs = ['docs/%s.md' % n for n in ORDER] + sorted(f for f in tracked if f.startswith('docs/plugins/'))
    missing = [f for f in tracked if f.startswith('docs/') and f.endswith('.md') and f not in docs]
    if missing:
        sys.exit('Add to ORDER: ' + ', '.join(missing))
    titles = {f: read(f).split('\n', 1)[0].lstrip('# ').strip() for f in docs}
    # The wiki has no folders: a page's name is its title.
    names = {f: re.sub(r'[^\w-]+', '-', t.replace('&', 'and')).strip('-') for f, t in titles.items()}
    assert len({n.lower() for n in names.values()}) == len(docs), 'two pages with one name'
    names['readme.MD'] = 'Home'

    def convert(source, text):
        def link(m):
            path, _, heading = m[1].partition('#')
            if not path or re.match(r'[a-z]+:', path):
                return m[0]
            target = posixpath.normpath(posixpath.join(posixpath.dirname(source), path))
            heading = '#' + heading if heading else ''
            if target in names:
                return '](%s/wiki/%s%s)' % (REPO, names[target], heading)
            if not os.path.exists(os.path.join(ROOT, target)):
                sys.exit('%s links to %s, which is not there' % (source, m[1]))
            return '](%s/blob/main/%s%s)' % (REPO, target, heading)
        # Not in code, where it is an example. A code block's fences are at the start of a line.
        parts = re.split(r'(^```.*?^```|`[^`\n]+`(?!\]))', text, flags=re.S | re.M)
        return ''.join(p if i % 2 else re.sub(r'\]\(([^)\s]+)\)', link, p) for i, p in enumerate(parts))

    def write(name, text):
        with open(os.path.join(out, name + '.md'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text.rstrip('\n') + '\n')

    for f in ['readme.MD'] + docs:
        body = read(f).split('\n', 1)[1].lstrip('\n')  # the wiki shows the title itself
        write(names[f], convert(f, body))
    item = '- [%s](' + REPO + '/wiki/%s)'
    write('_Sidebar', '\n'.join(
        [item % ('Home', 'Home')] + [item % (titles[f], names[f]) for f in docs if not f.startswith('docs/plugins/')] +
        ['', '**Plugins**', ''] + [item % (titles[f], names[f]) for f in docs if f.startswith('docs/plugins/')]))
    write('_Footer', 'This wiki is a copy of [docs](%s/tree/main/docs) in the repository, and changes made here are overwritten.' % REPO)
    print(len(docs) + 1, 'pages')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
