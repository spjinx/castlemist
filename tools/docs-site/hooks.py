"""MkDocs hook for the user-docs site (mkdocs.yml).

The repository README lives outside docs/. This hook adds it to the site as about.md
(Help > About the project; the home page is docs/index.md) and fixes its links at build
time, so the README itself keeps the links that work on GitHub:

* a link into docs/ that is a page or image on the site points at that page;
* any other relative link (research notes, LICENSE, external/README.md, ...) points
  at the file on GitHub, so it never breaks on the site.

On the other pages it points links to the README (../README.md) at about.md, and
logs a warning for any link to a page left off the site (research notes, plans, ...),
so `mkdocs build --strict` fails instead of publishing a dead link. Point those at
the file on GitHub instead: https://github.com/spjinx/castlemist/blob/master/docs/...
"""

import logging
import os
import posixpath
import re

from mkdocs.structure.files import File

REPO_URL = "https://github.com/spjinx/castlemist"
BRANCH = "master"
HOME_SRC = "README.md"
README_PAGE = "about.md"

log = logging.getLogger("mkdocs.hooks.castlemist")

# [text](target) and <img src="target">
LINK_RE = re.compile(r"(\]\()([^)\s]+)(\))|(\bsrc=\")([^\"]+)(\")")


def _repo_root(config):
    return os.path.dirname(os.path.abspath(config["config_file_path"]))


def on_files(files, config):
    path = os.path.join(_repo_root(config), HOME_SRC)
    with open(path, encoding="utf-8") as f:
        content = f.read()
    files.append(File.generated(config, README_PAGE, content=content))
    return files


def _rewrite(target, files, root):
    if _is_external(target):
        return target
    path, sep, anchor = target.partition("#")
    path = posixpath.normpath(path)
    if path.startswith("docs/"):
        rel = path[len("docs/"):]
        f = files.get_file_from_path(rel)
        if f is not None and not f.inclusion.is_excluded():
            return rel + sep + anchor
    kind = "tree" if os.path.isdir(os.path.join(root, path)) else "blob"
    return f"{REPO_URL}/{kind}/{BRANCH}/{path}{sep}{anchor}"


def _is_external(target):
    return bool(re.match(r"^[a-z][a-z0-9+.-]*:", target, re.I)) or target.startswith(("#", "/"))


def _check_page(markdown, page, files):
    """Other pages: README links go to about.md; links to excluded pages warn."""
    here = posixpath.dirname(page.file.src_uri)

    def sub(m):
        lead, target, tail = m.group(1, 2, 3) if m.group(1) else m.group(4, 5, 6)
        if _is_external(target):
            return m.group(0)
        path, sep, anchor = target.partition("#")
        rel = posixpath.normpath(posixpath.join(here, path))
        if rel == "../README.md":
            about = posixpath.relpath(README_PAGE, here or ".")
            return lead + about + sep + anchor + tail
        f = files.get_file_from_path(rel)
        if f is not None and f.inclusion.is_excluded():
            log.warning("Doc file '%s' links to '%s', which is not on the site; "
                        "link to the file on GitHub instead.", page.file.src_uri, target)
        return m.group(0)

    return LINK_RE.sub(sub, markdown)


def on_page_markdown(markdown, page, config, files):
    if page.file.src_uri != README_PAGE:
        return _check_page(markdown, page, files)
    root = _repo_root(config)

    def sub(m):
        if m.group(1):
            return m.group(1) + _rewrite(m.group(2), files, root) + m.group(3)
        return m.group(4) + _rewrite(m.group(5), files, root) + m.group(6)

    return LINK_RE.sub(sub, markdown)
