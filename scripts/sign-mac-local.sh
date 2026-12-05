#!/bin/sh
# ローカル用の Deskflow.app を固定の証明書で署名する。
#
# ad-hoc 署名では署名要件が cdhash になり、ビルドのたびに macOS の
# アクセシビリティ・入力監視の許可が外れる。ログインキーチェーンの
# 自己署名証明書で署名すると、要件が「識別子 + 証明書」になり、
# 同じ証明書を使い続ける限り許可が引き継がれる。
#
# 使い方: scripts/sign-mac-local.sh /path/to/Deskflow.app
# 証明書名は DESKFLOW_SIGN_IDENTITY で変更できる（既定: Deskflow Local Signing）。
set -eu

app=${1:?"使い方: $0 /path/to/Deskflow.app"}
name=${DESKFLOW_SIGN_IDENTITY:-"Deskflow Local Signing"}

# 同名の証明書が複数あると codesign が曖昧になるため、SHA-1 で指定する。
hashes=$(security find-identity -p codesigning | awk -v n="\"$name\"" 'index($0, n) { print $2 }' | sort -u)
count=$(printf '%s\n' "$hashes" | grep -c . || true)
if [ "$count" -ne 1 ]; then
  echo "エラー: 署名用の証明書「$name」が ${count} 件見つかりました（1 件だけ必要です）。" >&2
  exit 1
fi

codesign --force --deep --sign "$hashes" "$app"
codesign --verify --deep --strict "$app"

requirement=$(codesign -d -r- "$app" 2>&1 | sed -n 's/^designated => //p')
case "$requirement" in
  *cdhash*)
    echo "エラー: 署名要件が cdhash のままです: $requirement" >&2
    exit 1
    ;;
esac
echo "署名しました: $app"
echo "署名要件: $requirement"
