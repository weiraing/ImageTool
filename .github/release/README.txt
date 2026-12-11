ImageTool 便携版（Windows 64 位）
================================

【第一次使用】
1. 准备模型，二选一：
   a. 双击 download-models.bat，等待约 4.6 GB 模型下载完成。
      脚本会逐个校验 SHA-256，支持断点续传；重复运行只补缺失/损坏的文件。
      国内默认走 hf-mirror.com，不通时会自动切到 huggingface.co。
   b. 若 Release 页面提供了 models-*.zip，按需下载其中一个或几个分卷，
      把 zip 内的 models/ 目录解压到本压缩包根目录（与 ImageTool.exe 同级）。
      每个分卷都是独立可用的模型类别，可以只解压需要的部分。
2. 双击 ImageTool.exe 启动。

【只想下载部分模型】
在压缩包目录打开 PowerShell：
  powershell -ExecutionPolicy Bypass -File .\download-models.ps1 -Only upscale
  powershell -ExecutionPolicy Bypass -File .\download-models.ps1 -Only rembg,face
可用分类：upscale / rembg / colorize / face / inpaint / sam
强制重新下载：在命令末尾加 -Force
强制走官方源：加 -Endpoint https://huggingface.co

【目录说明】
  ImageTool.exe      主程序
  *.dll              Qt 运行库 + ONNX Runtime(DirectML) + DirectML
  plugins/           Qt 平台/图片格式/样式插件，不能删
  data/              运行素材（印章、模板、光标等），不能删
  models/            下载脚本生成的模型目录，程序会自动识别
  checksums.sha256   模型校验清单

【模型来源与许可】
模型来自 https://huggingface.co/weiraing/imagetool
其中部分权重（如 MAT Places512、Bria RMBG-2.0）为 CC BY-NC 非商用许可，
商用前请自行核对对应模型的许可条款。

【常见问题】
- 双击 exe 没反应：确认 plugins/platforms/qwindows.dll 与 exe 同目录。
- 提示缺少模型：重新运行 download-models.bat，或用 -Force 重下损坏文件。
- 没有独立显卡也能用：程序会自动回退到 CPU，只是速度较慢。
- DirectML 需要 Windows 10 1809 或更高版本。
