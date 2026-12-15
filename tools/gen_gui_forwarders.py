"""Generate the forwarding methods for FarplaneUI's two GUI objects from the Ashita SDK's interface.

The Ashita SDK declares its GUI as one interface of about 420 single-line pure virtual methods
(Ashita/plugins/sdk/imgui.h, "interface IGuiManager"). The host-comparison build needs two
classes that implement all of them:

  host::tsu::TsunagiGui   each method calls the same-named function of Tsunagi's own Dear ImGui
  host::GuiSwitch         each method calls the same method on whichever GUI is active

Writing 840 one-line methods by hand would hide mistakes, so they are generated. A handful of
methods need real code (fonts, visibility); those are only declared here and written by hand in
src/host/gui_tsunagi.cpp and src/host/gui_switch.cpp.

Outputs (committed, regenerate when the SDK header changes):
  src/host/generated/gui_interface.generated.hpp   the interface declaration, verbatim, for the one
                                                   file that is compiled against Tsunagi's ImGui
                                                   headers and so cannot include the SDK's imgui.h
  src/host/generated/gui_tsunagi.generated.inc
  src/host/generated/gui_switch.generated.inc

Usage, from the repo root:  python tools/gen_gui_forwarders.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SDK = os.path.join(ROOT, 'Ashita', 'plugins', 'sdk', 'imgui.h')
OUT = os.path.join(ROOT, 'src', 'host', 'generated')

# Methods written by hand in both classes (declared here, defined in the .cpp files).
MANUAL = {
    'GetVisible', 'SetVisible',
    'AddFontFromFileTTF', 'AddFontFromMemoryCompressedTTF', 'AddFontFromMemoryCompressedBase85TTF',
    'PushFont',
}
# Hand-written only on the Tsunagi side: contexts are ours to manage, not the caller's.
MANUAL_TSUNAGI = MANUAL | {'CreateContext', 'DestroyContext', 'GetCurrentContext', 'SetCurrentContext'}
MANUAL_SWITCH = MANUAL


def split_top_level(text, sep=','):
    parts, depth, cur = [], 0, ''
    for ch in text:
        if ch in '(<[{':
            depth += 1
        elif ch in ')>]}':
            depth -= 1
        if ch == sep and depth == 0:
            parts.append(cur)
            cur = ''
        else:
            cur += ch
    if cur.strip():
        parts.append(cur)
    return [p.strip() for p in parts]


def strip_default(param):
    depth = 0
    for i, ch in enumerate(param):
        if ch in '(<[{':
            depth += 1
        elif ch in ')>]}':
            depth -= 1
        elif ch == '=' and depth == 0:
            return param[:i].strip()
    return param.strip()


def arg_name(param):
    m = re.search(r'\(\s*\*\s*(\w+)\s*\)', param)  # function pointer: bool (*getter)(void*, int)
    if m:
        return m.group(1)
    p = re.sub(r'(\[[^\]]*\])+\s*$', '', param).strip()  # array: float v[3]
    m = re.search(r'(\w+)\s*$', p)
    return m.group(1) if m else None


def parse(line):
    s = line.strip()
    if not s.startswith('virtual '):
        return None
    m = re.match(r'virtual\s+(.*?)\s*=\s*0\s*;', s)
    if not m:
        raise SystemExit('cannot parse: ' + s)
    decl = m.group(1).replace('IMGUI_API ', '').strip()
    is_const = False
    if decl.endswith(' const'):
        is_const, decl = True, decl[:-6].rstrip()
    if not decl.endswith(')'):
        raise SystemExit('no parameter list: ' + s)
    depth, i = 0, len(decl) - 1
    while i >= 0:
        if decl[i] == ')':
            depth += 1
        elif decl[i] == '(':
            depth -= 1
            if depth == 0:
                break
        i -= 1
    head, params_text = decl[:i].rstrip(), decl[i + 1:-1].strip()
    m = re.search(r'(\w+)$', head)
    name, ret = m.group(1), head[:m.start()].strip()

    params, args, variadic = [], [], False
    if params_text not in ('', 'void'):
        for raw in split_top_level(params_text):
            if raw == '...':
                variadic = True
                continue
            p = strip_default(raw)
            params.append(p)
            a = arg_name(p)
            if a is None:
                raise SystemExit('no argument name in: ' + s)
            args.append(a)
    return dict(name=name, ret=ret, params=params, args=args, variadic=variadic, const=is_const)


def signature(m):
    plist = ', '.join(m['params'] + (['...'] if m['variadic'] else [])) or 'void'
    return '%s %s(%s)%s override' % (m['ret'], m['name'], plist, ' const' if m['const'] else '')


def body(m, call):
    """call(name) -> text of the callee, e.g. 'ImGui::Begin' or 'Active()->Begin'."""
    if not m['variadic']:
        return '{ return %s(%s); }' % (call(m['name']), ', '.join(m['args']))
    # A variadic method cannot pass its arguments on, so it goes through the va_list twin (NameV).
    inner = '%s(%s)' % (call(m['name'] + 'V'), ', '.join(m['args'] + ['va_']))
    if m['ret'] == 'void':
        return '{ va_list va_; va_start(va_, %s); %s; va_end(va_); }' % (m['args'][-1], inner)
    return '{ va_list va_; va_start(va_, %s); %s r_ = %s; va_end(va_); return r_; }' % (m['args'][-1], m['ret'], inner)


def main():
    lines = open(SDK, encoding='utf-8', errors='replace').read().splitlines()
    start = next(i for i, l in enumerate(lines) if l.strip() == 'interface IGuiManager')
    end = next(i for i in range(start, len(lines)) if lines[i].startswith('};'))
    block = lines[start:end + 1]
    methods = [m for m in (parse(l) for l in block) if m]

    os.makedirs(OUT, exist_ok=True)
    banner = '// GENERATED by tools/gen_gui_forwarders.py from Ashita/plugins/sdk/imgui.h. Do not edit.\n'

    with open(os.path.join(OUT, 'gui_interface.generated.hpp'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(banner)
        f.write('// The Ashita SDK\'s GUI interface declaration, verbatim (LGPL, see the SDK header). Included only by\n')
        f.write('// src/host/gui_tsunagi.cpp, after Tsunagi\'s imgui.h, which supplies the same types under the same names.\n')
        f.write('#pragma once\n#ifndef interface\n#define interface struct\n#endif\n#ifndef IMGUI_API\n#define IMGUI_API\n#endif\n\n')
        f.write('\n'.join(block) + '\n')

    def emit(path, manual, call):
        with open(os.path.join(OUT, path), 'w', encoding='utf-8', newline='\n') as f:
            f.write(banner)
            for m in methods:
                if m['name'] in manual:
                    f.write('%s;\n' % signature(m))
                else:
                    f.write('%s %s\n' % (signature(m), body(m, call)))

    emit('gui_tsunagi.generated.inc', MANUAL_TSUNAGI, lambda n: 'ImGui::' + n)
    emit('gui_switch.generated.inc', MANUAL_SWITCH, lambda n: 'Active()->' + n)
    print('%d methods (%d variadic)' % (len(methods), sum(m['variadic'] for m in methods)))


if __name__ == '__main__':
    sys.exit(main())
