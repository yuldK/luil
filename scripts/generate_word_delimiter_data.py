"""Unicode 16.0.0에서 낱말 편집의 구분자 표를 만든다.

낱말을 끊는 ASCII 밖 코드포인트는 문장 부호(일반 범주 P*), 공백 구분자(Z*), NEL(U+0085)이다.
Python의 `unicodedata`를 읽는다. 그 판이 16.0.0인 인터프리터로 돌린다.
"""
from pathlib import Path
import argparse
import sys
import unicodedata

UNICODE_VERSION = '16.0.0'
# NEL은 범주가 Cc지만 공백이다 (White_Space).
NEXT_LINE = 0x85


def is_delimiter(codepoint):
    return codepoint == NEXT_LINE or unicodedata.category(chr(codepoint))[0] in 'PZ'


def delimiter_ranges():
    ranges = []
    for codepoint in range(0x80, 0x110000):
        if not is_delimiter(codepoint):
            continue
        if ranges and ranges[-1][1] == codepoint - 1:
            ranges[-1][1] = codepoint
        else:
            ranges.append([codepoint, codepoint])
    return ranges


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    # 다른 판의 표로 만들면 글자소·줄 나눔 표와 판이 조용히 어긋난다.
    if unicodedata.unidata_version != UNICODE_VERSION:
        sys.exit(f'unicodedata의 판이 {unicodedata.unidata_version}이다. {UNICODE_VERSION}이어야 한다')
    lines = [
        '#pragma once',
        '',
        f'// Unicode {UNICODE_VERSION}의 문장 부호(P*)·공백 구분자(Z*)·NEL 가운데 ASCII 밖의 구간이다 (Unicode License V3).',
        '// scripts/generate_word_delimiter_data.py로 다시 만든다.',
        '',
        'inline constexpr word_delimiter_range word_delimiter_ranges[] {',
    ]
    lines += [f'    {{ 0x{begin:X}, 0x{end:X} }},' for begin, end in delimiter_ranges()]
    lines += ['};', '']
    args.output.write_bytes('\r\n'.join(lines).encode())


if __name__ == '__main__':
    main()
