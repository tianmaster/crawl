"""Compile narrow-layout regression checks against the production algorithms.

Font splitting is compiled from fontwrapper-ft.cc with a deterministic font
adapter, so these checks need neither OpenGL nor an Android device.
Run: python tools/test_narrow_ui.py [--cxx path/to/g++]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=shutil.which('g++'))
    args = parser.parse_args()
    if not args.cxx:
        parser.error('provide --cxx or put g++ on PATH')
    source = (ROOT / 'source/fontwrapper-ft.cc').read_text(encoding='utf-8')
    start = source.index('static int _find_newline(')
    end = source.index('/**\n * Render a tooltip', start)
    split_code = source[start:end]
    source = (ROOT / 'source/precision-menu.cc').read_text(encoding='utf-8')
    start = source.index('static string _cut_to_columns(')
    end = source.index('void TextItem::_wrap_text()', start)
    cut_code = source[start:end]
    work = ROOT.parent / 'local/tmp/narrow-ui-tests'
    work.mkdir(parents=True, exist_ok=True)
    harness = r'''
#include <algorithm>
#include <cassert>
#include <climits>
#include <cstring>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include "ui-layout.h"
using namespace std;
int utf8towc(char32_t* out, const char* p) {
    if (!*p) return 0;
    auto c = (unsigned char)*p;
    int n = c < 128 ? 1 : c < 224 ? 2 : c < 240 ? 3 : 4;
    *out = c & (n == 1 ? 127 : (1 << (7-n))-1);
    for (int i=1; i<n; ++i) *out = (*out << 6) | (p[i] & 63);
    return n;
}
int wcwidth(char32_t c) { return c >= 0x4e00 ? 2 : 1; }
char* next_glyph(char* p) { char32_t c; return p + utf8towc(&c, p); }
char* prev_glyph(char* p, char* start) {
    if (p == start) return start;
    do { --p; } while (p > start && ((unsigned char)*p & 192) == 128);
    return p;
}
struct formatted_string {
    string value;
    formatted_string(string s="") : value(s) {}
    string tostring() const { return value; }
    formatted_string substr_bytes(int start, int length) const {
        return value.substr(start, length);
    }
    formatted_string& operator+=(const formatted_string& s) {
        value += s.value; return *this;
    }
    formatted_string& operator+=(const char* s) { value += s; return *this; }
};
struct FTFontWrapper {
    unsigned int char_height() { return 1; }
    int find_index_before_width(const char* p, int width) {
        int used=0;
        for (const char* cp=p; *cp; ) {
            if (*cp == '\n') return INT_MAX;
            char32_t c; int n=utf8towc(&c, cp);
            used += wcwidth(c);
            if (used > width) return cp-p;
            cp += n;
        }
        return INT_MAX;
    }
    formatted_string split(const formatted_string&, unsigned int, unsigned int);
};
'''
    checks = r'''
int main() {
    FTFontWrapper font;
    auto check = [&](string text, unsigned int width, unsigned int height,
                     string expected) {
        string actual=font.split(formatted_string(text),width,height).tostring();
        if (actual != expected) {
            cerr << "split mismatch: " << text << " -> " << actual << endl;
            abort();
        }
    };
    check("abcdef", 0, 2, "");
    check("abcdef", 3, 0, "");
    check("abcdef", 1, 1, "a");
    check("abcdef", 2, 1, "ab");
    check("abcdef", 3, 2, "abc\ndef");
    check("abcdefghij", 3, 2, "abc\ndef");
    check("one two three", 5, 2, "one\ntwo t");
    check("a\nb\nc", 3, 2, "a\nb");
    check("abcdef", 3, UINT_MAX, "abc\ndef");
    check(u8"火焰剑甲乙", 4, 2, u8"火焰\n剑甲");
    check(u8"火焰", 1, 2, "");
    assert(_cut_to_columns("abcdef", 2, false) == "ab");
    assert(_cut_to_columns("<red>abcd</red>", 2, true) == "<red>ab");
    assert(_cut_to_columns("<<abcd", 3, true) == "<<ab");
    assert(_cut_to_columns(u8"火焰剑", 4, false) == u8"火焰");
    assert(_cut_to_columns("abc\ndef", 9, false) == "abc");
    assert(ui::shrink_to_fit({1,1,1},1) == vector<int>({0,0,1}));
    assert(ui::shrink_to_fit({0,10,0,10},3) == vector<int>({0,1,0,2}));
    assert(ui::shrink_to_fit({10,20},0) == vector<int>({0,0}));
    mt19937 random(42);
    for (int sample=0; sample<10000; ++sample) {
        vector<int> minima(random()%50);
        for (int& n : minima) n=random()%1000;
        int extent=random()%1000;
        auto sizes=ui::shrink_to_fit(minima,extent);
        int total=accumulate(minima.begin(),minima.end(),0);
        assert(accumulate(sizes.begin(),sizes.end(),0) == (total ? extent : 0));
        for (size_t i=0;i<sizes.size();++i) {
            assert(sizes[i]>=0);
            assert(minima[i] || sizes[i]==0);
        }
    }
    cout << "PASS: font clipping, UTF-8, markup, unlimited measurement, "
            "and 10000 constrained layout cases" << endl;
}
'''
    cpp = work / 'test.cc'
    cpp.write_text(harness + split_code + cut_code + checks, encoding='utf-8')
    exe = work / ('test.exe' if os.name == 'nt' else 'test')
    env = os.environ.copy()
    env['PATH'] = str(Path(args.cxx).resolve().parent) + os.pathsep + env['PATH']
    subprocess.run([args.cxx, '-std=c++11', '-Wall', '-Wextra',
                    '-I' + str(ROOT / 'source'), str(cpp), '-o', str(exe)],
                   check=True, env=env)
    subprocess.run([str(exe)], check=True, env=env)


if __name__ == '__main__':
    main()
