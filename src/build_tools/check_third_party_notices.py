#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Checks that every third-party component Oshiruko ships has a notice.

The component list is src/data/installer/third_party_components.json. It maps
every file of the macOS package to the components it carries, symbols and
linked libraries to the libraries built into the binaries, and every external
dependency in src/MODULE.bazel to a component or to "not shipped".

  check_third_party_notices.py --source
      Source checks: the root THIRD_PARTY_NOTICES.md and the copy the package
      installs (src/data/installer/) are identical; every component has its
      heading and required licence texts in it; every MODULE.bazel dependency
      is listed; the macOS app bundles the notices.
  check_third_party_notices.py --app Mozc.app | --app-zip mozc_macos.zip
  check_third_party_notices.py --pkg Oshiruko.pkg
      Package checks: the app carries Contents/Resources/THIRD_PARTY_NOTICES.md
      identical to the source copy; every file in the app (and, for a .pkg,
      in the installer) is covered by a rule; each binary's non-system linked
      libraries and recognised static libraries are known; every component
      found has an entry in the notices.

Exits 0 when everything passes, 1 with one line per problem otherwise.
"""

import argparse
import fnmatch
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

SRC_DIR = pathlib.Path(__file__).resolve().parent.parent
REPO_DIR = SRC_DIR.parent
MANIFEST = SRC_DIR / 'data' / 'installer' / 'third_party_components.json'
NOTICES = SRC_DIR / 'data' / 'installer' / 'THIRD_PARTY_NOTICES.md'
ROOT_NOTICES = REPO_DIR / 'THIRD_PARTY_NOTICES.md'
NOTICES_NAME = 'THIRD_PARTY_NOTICES.md'
MACHO_MAGICS = {
    b'\xcf\xfa\xed\xfe', b'\xce\xfa\xed\xfe', b'\xca\xfe\xba\xbe',
    b'\xbe\xba\xfe\xca',
}

_REPO_RULE_CALLS = (
    'bazel_dep', 'http_archive', 'http_file', 'new_local_repository',
    'pkg_config_repository', 'qt_mac_repository', 'windows_sdk_repository',
    'dotnet_tool_repository',
)


def load_manifest(path=MANIFEST):
  with open(path, encoding='utf-8') as f:
    return json.load(f)


def headings(notices_text):
  return {line.rstrip() for line in notices_text.splitlines()
          if line.startswith('#')}


def _squash(text):
  return ' '.join(text.split())


def section(notices_text, heading):
  """The text under `heading` up to the next heading of the same or a higher
  level. Lines inside ``` fences are text, never headings."""
  level = len(heading) - len(heading.lstrip('#'))
  out = None
  fenced = False
  for line in notices_text.splitlines():
    if line.startswith('```'):
      fenced = not fenced
    elif not fenced and line.startswith('#'):
      this_level = len(line) - len(line.lstrip('#'))
      if out is not None and this_level <= level:
        break
      if out is None and line.rstrip() == heading:
        out = []
        continue
    if out is not None:
      out.append(line)
  return '' if out is None else '\n'.join(out)


def check_notices_text(manifest, notices_text, component_ids=None):
  """Problems for components missing a heading or a required text."""
  problems = []
  present = headings(notices_text)
  components = manifest['components']
  ids = sorted(components) if component_ids is None else sorted(component_ids)
  for cid in ids:
    entry = components.get(cid)
    if entry is None:
      problems.append(f'component "{cid}" is not in {MANIFEST.name}')
      continue
    if entry['heading'] not in present:
      problems.append(
          f'{NOTICES_NAME} has no entry for "{cid}" '
          f'(expected the heading "{entry["heading"]}")')
    for text in entry.get('texts', []):
      if text not in notices_text:
        problems.append(
            f'{NOTICES_NAME} entry for "{cid}" lacks the text "{text}"')
    own = _squash(section(notices_text, entry['heading']))
    for text in entry.get('section_texts', []):
      if _squash(text) not in own:
        problems.append(
            f'{NOTICES_NAME} section "{entry["heading"]}" for "{cid}" lacks '
            f'the text "{text}"')
  return problems


def module_dependency_names(module_text):
  """Names of external repositories declared in a MODULE.bazel text."""
  names = []
  pattern = re.compile(
      r'^(' + '|'.join(_REPO_RULE_CALLS) + r')\(\s*\n\s*name\s*=\s*"([^"]+)"',
      re.M)
  for match in pattern.finditer(module_text):
    names.append(match.group(2))
  return names


def check_module_deps(manifest, module_text):
  problems = []
  listed = manifest['module_deps']
  for name in module_dependency_names(module_text):
    if name not in listed:
      problems.append(
          f'MODULE.bazel dependency "{name}" is not classified in '
          f'{MANIFEST.name} "module_deps" (a component id or "not shipped: ...")')
      continue
    value = listed[name]
    if not value.startswith('not shipped') and value not in manifest['components']:
      problems.append(f'module_deps "{name}" names unknown component "{value}"')
  return problems


def check_source(manifest):
  problems = []
  if not NOTICES.is_file():
    return [f'missing {NOTICES.relative_to(REPO_DIR)}']
  notices_text = NOTICES.read_text(encoding='utf-8')
  if ROOT_NOTICES.is_file():
    if ROOT_NOTICES.read_bytes() != NOTICES.read_bytes():
      problems.append(
          f'{ROOT_NOTICES.relative_to(REPO_DIR)} and '
          f'{NOTICES.relative_to(REPO_DIR)} differ; they must be identical')
  # The root copy is outside the Bazel workspace, so a Bazel test only sees
  # the src/ copy.
  problems += check_notices_text(manifest, notices_text)
  module = SRC_DIR / 'MODULE.bazel'
  if module.is_file():
    problems += check_module_deps(manifest, module.read_text(encoding='utf-8'))
  mac_build = SRC_DIR / 'mac' / 'BUILD.bazel'
  if mac_build.is_file() and (
      '"//data/installer:THIRD_PARTY_NOTICES.md"' not in
      mac_build.read_text(encoding='utf-8')):
    problems.append('src/mac/BUILD.bazel does not bundle '
                    '//data/installer:THIRD_PARTY_NOTICES.md into Mozc.app')
  return problems


def _glob_match(path, pattern):
  """fnmatch where '**' spans directories and '*' does not."""
  regex = ''
  i = 0
  while i < len(pattern):
    if pattern.startswith('**/', i):
      regex += '(?:.*/)?'
      i += 3
    elif pattern.startswith('**', i):
      regex += '.*'
      i += 2
    elif pattern[i] == '*':
      regex += '[^/]*'
      i += 1
    elif pattern[i] == '?':
      regex += '[^/]'
      i += 1
    else:
      regex += re.escape(pattern[i])
      i += 1
  return re.fullmatch(regex, path) is not None


def _expand(manifest, ids):
  out = []
  for cid in ids:
    if cid == 'binaries':
      out += manifest['binaries']
    else:
      out.append(cid)
  return out


def components_for(rules, manifest, rel_path):
  found = None
  for rule in rules:
    if _glob_match(rel_path, rule['glob']):
      found = (found or []) + _expand(manifest, rule['components'])
  return found


def is_macho(path):
  try:
    with open(path, 'rb') as f:
      return f.read(4) in MACHO_MAGICS
  except OSError:
    return False


def tool_output(args):
  return subprocess.run(args, check=False, capture_output=True,
                        text=True, errors='replace').stdout


def linked_libraries(path):
  out = tool_output(['/usr/bin/otool', '-L', path])
  libs = []
  for line in out.splitlines()[1:]:
    line = line.strip()
    if not line or line.endswith(':'):
      continue
    libs.append(line.split(' (')[0])
  return libs


def symbol_text(path):
  # -C demangles C++ names, so patterns such as "absl::" match.
  return tool_output(['/usr/bin/nm', '-C', path])


def scan_binary(manifest, path, rel_path, nm=symbol_text,
                libs=linked_libraries):
  """Components found inside one Mach-O file, and problems."""
  found = set()
  problems = []
  for lib in libs(path):
    if any(lib.startswith(p) for p in manifest['system_library_prefixes']):
      continue
    for rule in manifest['linked_libraries']:
      if rule['pattern'] in lib:
        found.add(rule['component'])
        break
    else:
      problems.append(f'{rel_path} links "{lib}", which no rule in '
                      f'{MANIFEST.name} "linked_libraries" covers')
  symbols = nm(path)
  for rule in manifest['symbols']:
    if rule['pattern'] in symbols:
      found.add(rule['component'])
  return found, problems


def walk_files(root):
  root = pathlib.Path(root)
  for path in sorted(root.rglob('*')):
    if path.is_symlink() or path.is_file():
      yield path, path.relative_to(root).as_posix()


def check_app(manifest, app_dir, nm=symbol_text, libs=linked_libraries):
  """Checks an unpacked Mozc.app. Returns (components, problems)."""
  app_dir = pathlib.Path(app_dir)
  contents = app_dir / 'Contents'
  problems = []
  found = set()
  if not contents.is_dir():
    return found, [f'{app_dir} is not an app bundle (no Contents/)']
  bundled = contents / 'Resources' / NOTICES_NAME
  if not bundled.is_file():
    problems.append(f'{app_dir.name}/Contents/Resources/{NOTICES_NAME} '
                    'is missing from the built app')
  elif NOTICES.is_file() and bundled.read_bytes() != NOTICES.read_bytes():
    problems.append(f'{app_dir.name}/Contents/Resources/{NOTICES_NAME} '
                    'differs from src/data/installer/THIRD_PARTY_NOTICES.md')
  for path, rel in walk_files(contents):
    if path.is_symlink():
      continue  # framework links; their targets are checked
    ids = components_for(manifest['app_files'], manifest, rel)
    if ids is None:
      problems.append(f'{app_dir.name}/Contents/{rel} is not covered by any '
                      f'rule in {MANIFEST.name} "app_files"')
      continue
    found.update(ids)
    if rel == manifest['dictionary_binary']:
      found.update(manifest['dictionary_components'])
    if rel == manifest['config_binary']:
      found.update(manifest['config_components'])
    if is_macho(path):
      more, binary_problems = scan_binary(manifest, str(path), rel, nm, libs)
      found.update(more)
      problems += binary_problems
  return found, problems


def check_package_dir(manifest, expanded, nm=symbol_text,
                      libs=linked_libraries):
  """Checks a .pkg expanded with pkgutil --expand-full."""
  expanded = pathlib.Path(expanded)
  problems = []
  found = set()
  apps = list(expanded.glob('*.pkg/Payload/Library/Input Methods/*.app'))
  if len(apps) != 1:
    return found, [f'expected one app under Payload/Library/Input Methods, '
                   f'found {len(apps)}']
  app = apps[0]
  app_found, app_problems = check_app(manifest, app, nm, libs)
  found |= app_found
  problems += app_problems
  for path, rel in walk_files(expanded):
    if rel.startswith(app.relative_to(expanded).as_posix() + '/'):
      continue
    ids = components_for(manifest['package_files'], manifest, rel)
    if ids is None:
      problems.append(f'{rel} in the package is not covered by any rule in '
                      f'{MANIFEST.name} "package_files"')
      continue
    found.update(ids)
  return found, problems


def report(found, problems, manifest):
  notices_text = NOTICES.read_text(encoding='utf-8') if NOTICES.is_file() else ''
  problems = problems + check_notices_text(manifest, notices_text, found)
  for p in problems:
    print('FAIL: ' + p)
  if not problems:
    print(f'OK: {len(found)} components, each with an entry in '
          f'{NOTICES_NAME}')
  return 0 if not problems else 1


def main(argv=None):
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  group = parser.add_mutually_exclusive_group(required=True)
  group.add_argument('--source', action='store_true')
  group.add_argument('--app')
  group.add_argument('--app-zip')
  group.add_argument('--pkg')
  args = parser.parse_args(argv)
  manifest = load_manifest()
  if args.source:
    problems = check_source(manifest)
    for p in problems:
      print('FAIL: ' + p)
    if not problems:
      print(f'OK: {len(manifest["components"])} components listed, '
            f'{NOTICES_NAME} copies identical, MODULE.bazel classified')
    return 0 if not problems else 1
  if args.app:
    found, problems = check_app(manifest, args.app)
    return report(found, problems, manifest)
  tmp = tempfile.mkdtemp(prefix='notices_check_')
  try:
    if args.app_zip:
      with zipfile.ZipFile(args.app_zip) as z:
        z.extractall(tmp)
      # zipfile drops the executable bits and symlinks do not matter here.
      apps = list(pathlib.Path(tmp).glob('*.app'))
      if len(apps) != 1:
        print(f'FAIL: expected one .app in {args.app_zip}, found {len(apps)}')
        return 1
      found, problems = check_app(manifest, apps[0])
    else:
      expanded = os.path.join(tmp, 'expanded')
      subprocess.run(['/usr/sbin/pkgutil', '--expand-full', args.pkg, expanded],
                     check=True, capture_output=True)
      found, problems = check_package_dir(manifest, expanded)
    return report(found, problems, manifest)
  finally:
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
  sys.exit(main())
