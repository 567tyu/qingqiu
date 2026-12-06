#!/usr/bin/env bash
# ==============================================================================
# 在你自己的机器上运行本脚本，把仓库推送到 GitHub。
# 用法：
#   1) 先把整个 qingqiu_repo 目录拷到你自己的电脑
#   2) 设置 token（或用 gh 登录）：export GH_TOKEN='你的GitHub令牌'
#   3) cd qingqiu_repo && ./push.sh
# 仓库名：qingqiu（清秋的拼音）
# ==============================================================================
set -e
REPO_NAME="qingqiu"

if [ -n "$GH_TOKEN" ]; then
  echo "[*] 使用 GH_TOKEN 创建仓库（需 repo 权限）"
  curl -s -H "Authorization: token $GH_TOKEN" \
       -H "Accept: application/vnd.github+json" \
       https://api.github.com/user/repos \
       -d "{\"name\":\"$REPO_NAME\",\"description\":\"青秋 · 本地悬浮工具面板 v14\",\"private\":false}" \
    | grep -q '"full_name"' && echo "[*] 仓库已创建/已存在" || echo "[!] 创建失败或已存在，继续尝试推送"
  URL="https://${GH_TOKEN}@github.com/\$(gh api user --jq .login 2>/dev/null || echo YOUR_USERNAME)/${REPO_NAME}.git"
  # 用 token 直接取用户名
  USER=$(curl -s -H "Authorization: token $GH_TOKEN" https://api.github.com/user | grep -o '"login": *"[^"]*"' | head -1 | cut -d'"' -f4)
  URL="https://${GH_TOKEN}@github.com/${USER}/${REPO_NAME}.git"
else
  echo "[*] 未设置 GH_TOKEN，使用已登录的 gh / git 凭证"
  USER=$(gh api user --jq .login)
  gh repo create "$REPO_NAME" --public --source=. --remote=origin --push 2>/dev/null || {
    git remote add origin "https://github.com/${USER}/${REPO_NAME}.git"
  }
  URL="origin"
fi

git remote remove origin 2>/dev/null || true
if [ "$URL" = "origin" ]; then
  USER=$(gh api user --jq .login)
  git remote add origin "https://github.com/${USER}/${REPO_NAME}.git"
else
  git remote add origin "$URL"
fi

echo "[*] 推送到 $REPO_NAME ..."
git branch -M main
git push -u origin main
echo "[✓] 完成：https://github.com/${USER}/${REPO_NAME}"
echo "[!] 提醒：如果 URL 里含 token，推送后请执行：git remote set-url origin https://github.com/${USER}/${REPO_NAME}.git 清除凭证"
