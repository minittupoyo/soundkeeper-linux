# Sound Keeper for Linux

[English](README.md)

[vrubleg/soundkeeper](https://github.com/vrubleg/soundkeeper) v1.3.7のLinux(PipeWire)版。無音に近い信号を流し続けて、SPDIF/HDMIなどのオーディオ出力がスリープするのを防ぎます。

## ビルドとインストール

必要なもの: C++20コンパイラ、make、pkg-config、libpipewire、libsystemd

```sh
make
make install    # ~/.local/binとsystemdユーザーユニットを配置
systemctl --user daemon-reload
systemctl --user enable --now soundkeeper
```

設定を変える場合は`systemctl --user edit soundkeeper`で次のように指定します。

```ini
[Service]
ExecStart=
ExecStart=%h/.local/bin/soundkeeper digital
```

## 使い方

```sh
soundkeeper [設定...]
```

上流と同じく、設定は引数か実行ファイル名(例: `SoundKeeperSineF10A5`)で指定します。

| 対象デバイス | 内容 |
| --- | --- |
| `primary` | デフォルトの出力(既定) |
| `all` | すべてのハードウェア出力 |
| `digital` | SPDIF/HDMIのみ |
| `analog` | SPDIF/HDMI以外 |
| `marked` | 名前に`!`を含む出力(仮想シンクも対象) |

| 信号 | 内容 |
| --- | --- |
| `fluctuate` | 1秒に50回、最小の非ゼロ値を出力(既定) |
| `openonly` | 出力を開くだけ |
| `zero` | 無音 |
| `sine` | 正弦波(1Hz、振幅1%) |
| `white` / `brown` / `pink` | ノイズ(振幅1%) |

パラメータ: `-f`周波数(Hz)、`-a`振幅(%)、`-l`再生秒数、`-w`待機秒数、`-t`フェード秒数

| その他 | 内容 |
| --- | --- |
| `sleepd` | 全ディスプレイがオフの間は停止 |
| `sleepl` | セッションがロック中は停止(logindの`LockedHint`を設定するロッカーが必要) |
| `sleepy` | 上記の両方 |
| `remote` | ネットワーク出力も対象にする |
| `kill` | 実行中のインスタンスを終了 |
| `--verbose` | 動作ログを出力 |

`marked`で使う名前はWirePlumberの設定で変更できます(`~/.config/wireplumber/wireplumber.conf.d/51-mark.conf`)。

```
monitor.alsa.rules = [
  {
    matches = [ { node.name = "alsa_output.pci-0000_00_00.0.hdmi-stereo" } ]
    actions = { update-props = { node.description = "HDMI !" } }
  }
]
```

## 上流との違い

- WASAPIの代わりにPipeWireのネイティブAPIを使用します。
- PipeWireがソフトウェアで音量を適用するデバイスでは、`fluctuate`の値が0に丸められないように音量分を逆補正します。ミュート中や音量0では信号は届きません。
- 音声の再生がシステムのサスペンドを妨げる問題はWindows固有のため、アイドルタイマーとサスペンド監視はありません。
