"""설명서의 저장소 수치(홈·개요·시험과 빌드 문서)를 기준 커밋에서 센다.

    python3 docs/manual/tools/repo_stats.py 103a58d

구현 소스 줄 수는 src/의 모든 파일을, tests/ 줄 수는 tests/의 모든 파일을 wc -l처럼 센다.
TEST_CASE·SECTION·REQUIRE·CHECK는 tests/의 C++ 계열 파일에서 센다. 기준 커밋을 옮기면 다시 돌려 문서의 수치를 맞춘다.
"""
import os, subprocess, sys, re
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
rev = sys.argv[1]
def files(prefix):
    return subprocess.run(['git','-C',ROOT,'ls-tree','-r','--name-only',rev,'--',prefix],capture_output=True,text=True).stdout.split()
def content(f):
    return subprocess.run(['git','-C',ROOT,'show',f'{rev}:{f}'],capture_output=True).stdout
def lines(fs):
    return sum(content(f).count(b'\n') for f in fs)
out = {}
out['src_all'] = lines(files('src'))
for d in ['src/ui','src/win32','src/macos','src/net','src/android','src/ios','src/host','src/text','src/theme']:
    fs = files(d); out[d] = (lines(fs), len(fs))
inc = files('include/luil'); out['include/luil'] = (lines(inc), len(inc))
tf = files('tests'); out['tests'] = (lines(tf), len(tf))
cpp = [f for f in tf if re.search(r'\.(cpp|h|hpp|mm|c)$', f)]
out['tests_cpp_lines'] = lines(cpp)
ex = [f for f in files('examples') if re.search(r'\.(cpp|h|hpp|mm|c)$', f)]
out['examples_cpp'] = (lines(ex), len(ex))
out['docs_md'] = len([f for f in files('docs') if f.endswith('.md') and not f.startswith('docs/manual/')])
tc = sec = req = 0; tags = set()
for f in cpp:
    t = content(f).decode('utf-8','replace')
    tc += len(re.findall(r'\bTEST_CASE\s*\(', t))
    sec += len(re.findall(r'\bSECTION\s*\(', t))
    req += len(re.findall(r'\b(?:REQUIRE|CHECK)(?:_[A-Z_]+)?\s*\(', t))
    for m in re.finditer(r'TEST_CASE\s*\(\s*"(?:[^"\\]|\\.)*"\s*,\s*"([^"]*)"', t):
        tags.update(re.findall(r'\[[^\]]+\]', m.group(1)))
out['test_cases'] = tc; out['sections'] = sec; out['require_check'] = req; out['tags'] = len(tags)
for k, v in out.items(): print(k, v)
