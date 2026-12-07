#!/usr/bin/env python3
"""按 .gitmodules + GitHub API 记录的提交号，从 codeload 下载 esp-idf 子模块。

背景：本机 git 协议访问 github.com 不通（代理只放行 HTTPS GET），
但 api.github.com 与 codeload.github.com 可用，所以用 API 取子模块 SHA、
用 codeload 下 zip，效果等价于 `git submodule update --init --recursive`。

用法：
  python tools/fetch_idf_submodules.py --idf-path D:\\...\\esp-idf [--tag v5.4.1]
"""
import argparse
import json
import os
import re
import shutil
import sys
import urllib.request
import zipfile


def parse_gitmodules(idf):
    txt = open(os.path.join(idf, ".gitmodules"), encoding="utf-8").read()
    out = {}
    for block in txt.split("[submodule")[1:]:
        p = re.search(r'path\s*=\s*(\S+)', block)
        u = re.search(r'url\s*=\s*(\S+)', block)
        if p and u:
            out[p.group(1)] = u.group(1)
    return out


def resolve(url):
    # ../../owner/repo.git -> https://github.com/owner/repo
    if url.startswith(".."):
        parts = [p for p in url.split("/") if p not in ("..", "")]
        return f"https://github.com/{parts[0]}/{parts[1]}"
    return url.rstrip("/")


def api(url):
    req = urllib.request.Request(url, headers={"User-Agent": "esp32-audio-setup"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--idf-path", required=True)
    ap.add_argument("--tag", default="v5.4.1")
    ap.add_argument("--tmp", default=None, help="zip 缓存目录，默认 <idf>/../tmp")
    args = ap.parse_args()

    idf = os.path.abspath(args.idf_path)
    tmp = args.tmp or os.path.join(os.path.dirname(idf), "tmp")
    os.makedirs(tmp, exist_ok=True)

    print(f"esp-idf: {idf}")
    print(f"tag    : {args.tag}")

    commit = api(f"https://api.github.com/repos/espressif/esp-idf/commits/{args.tag}")
    tree_sha = commit["commit"]["tree"]["sha"]
    tree = api(f"https://api.github.com/repos/espressif/esp-idf/git/trees/{tree_sha}?recursive=1")
    subs = {e["path"]: e["sha"] for e in tree["tree"] if e["mode"] == "160000"}
    mods = parse_gitmodules(idf)
    print(f"子模块 : {len(subs)} 个\n")

    ok, failed = 0, []
    for path, sha in subs.items():
        if path not in mods:
            failed.append((path, "no .gitmodules entry"))
            continue
        repo = resolve(mods[path]).split("github.com/")[-1]
        if repo.endswith(".git"):
            repo = repo[:-4]
        url = f"https://codeload.github.com/{repo}/zip/{sha}"
        zpath = os.path.join(tmp, repo.replace("/", "_") + ".zip")
        dst = os.path.join(idf, path.replace("/", os.sep))
        try:
            if not os.path.exists(zpath):
                print(f"  下载 {repo}@{sha[:8]} ...", flush=True)
                with urllib.request.urlopen(url, timeout=300) as r, open(zpath, "wb") as f:
                    shutil.copyfileobj(r, f)
            os.makedirs(dst, exist_ok=True)
            with zipfile.ZipFile(zpath) as z:
                pref = z.namelist()[0].split("/")[0] + "/"
                for n in z.namelist():
                    if n.endswith("/") or not n.startswith(pref):
                        continue
                    out = os.path.join(dst, n[len(pref):].replace("/", os.sep))
                    os.makedirs(os.path.dirname(out), exist_ok=True)
                    with z.open(n) as src, open(out, "wb") as f:
                        shutil.copyfileobj(src, f)
            ok += 1
            print(f"  ok   {path}", flush=True)
        except Exception as e:  # noqa: BLE001
            failed.append((path, str(e)))
            print(f"  FAIL {path}: {e}", flush=True)

    print(f"\n完成 {ok} / 失败 {len(failed)}")
    for p, e in failed:
        print(f"  ! {p}: {e}")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
