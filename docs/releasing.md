# 发布流程

## 持续集成与发布

GitHub Actions 承担全部构建与打包，本地只需要工具链用来验证改动：

| 工作流 | 触发 | 做什么 |
| --- | --- | --- |
| `ci.yml` | push 到 main、PR、手动 | 秒级静态检查 + Windows 上编译、跑单元测试、`--list` 冒烟 |
| `release.yml` | 推送 `v*` 标签、手动试跑 | 校验 tag、版本号与发布说明 → 编译 → 测试 → NSIS 安装包 + 便携 zip + 对应源码 → `SHA256SUMS.txt` → 发布 Release |
| `pr-safety.yml` | 外部 PR | 扫描网络访问、启动程序、写文件等危险改动，结果只作提示，不阻断合并 |

`ci.yml` 和 `release.yml` 共用的静态检查，可以在本地一条命令跑完：

```bash
bash scripts/check-static.sh
```

`make test` 以 `tests/*_test.cpp` 为唯一来源：目录里的测试会被自动发现、并行编译和运行（`linux_hid_test` 除外）；测试若需要额外驱动源码或特殊编译参数，在 `Makefile` 中用 `<name>_SOURCES` / `<name>_CXXFLAGS` 声明。

## 发布新版本

版本号共五处，`scripts/check-version.sh` 会一起校验：

1. 同步修改 `installer/*.nsi` 的 `APP_VERSION`、`res/app.rc` 的 `FILEVERSION`/`PRODUCTVERSION` 与两个版本字符串，以及 README 中的安装包文件名。
2. 复制 `docs/release-notes/TEMPLATE.md` 为 `docs/release-notes/vX.Y.Z.md`，按模板填写本版本更新详情。
3. 提交后打标签并推送；`release.yml` 会校验版本号与发布说明，自动打包并发布 Release。

   ```bash
   # 把 X.Y.Z 换成实际版本
   git tag vX.Y.Z && git push origin vX.Y.Z
   ```

被打上标签的提交如果版本号不一致、发布说明缺失或仍含模板占位符，`release.yml` 会在编译前就停下；打包完成后 `dist/` 里还会多一份 `SHA256SUMS.txt`，可用于核对下载到的安装包。

> 版本号策略：没有维护者明确要求时只递增 `1.2.x` 的补丁位（`1.2.1`、`1.2.2`…），不要自行提升到 `1.3.0`、`1.4.0` 之类的次版本号；`scripts/check-version.sh` 会拦住 `1.2.x` 以外的版本。
