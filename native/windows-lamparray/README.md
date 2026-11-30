# Action75 虚拟 LampArray 原型

通过 Windows 11「动态光效」的设备亮度滑块调节 Action75 副屏背光，副屏处于 HMD 输出时也可使用。KMDF 驱动通过 VHF 注册单灯 LampArray，用户态桥接读取虚拟灯的 RGB 数值，再通过 Action75 的 XSHID 背光接口发送升降档命令。

## 构建与运行

需要 Windows 11 x64、Visual Studio C++ x64 工具、Windows SDK 和 WDK 10.0.26100.0，以及 PowerShell 7。构建脚本使用 KMDF 1.33，并生成本机测试签名驱动包。

1. 在本目录运行 `.\Build-Prototype.ps1 -WdkRoot <WDK 根目录> -VcVars <vcvars64.bat 路径>`。WDK 根目录应包含 `Include`、`Lib`、`bin` 和 `tools`。
2. 在已启用测试签名的开发机上，用管理员 PowerShell 运行 `.\Install-Prototype.ps1 -WdkRoot <同一 WDK 根目录>`。脚本将本次构建的测试证书加入本机信任存储，使用 DevCon 安装或更新 `ROOT\ACTION75LAMPRGB` 虚拟设备。
3. 在 Windows 设置的「个性化 → 动态光效」选择原型设备，把灯效设为**纯色白光**，运行 `.\Run-Bridge.ps1 -DryRun` 并拖动设备亮度滑块，确认控制台能读到目标档位。
4. 停止空跑后，运行 `.\Run-Bridge.ps1` 启用背光输出。在另一个终端创建 `-StopFile` 指定的文件可停止桥接，默认文件为本目录下的 `stop-bridge`。再次启动前移除该文件。

## 亮度映射

纯色白光的 256 个输入值映射到八档（索引 0–7），0% 对应仍亮的最低档。其他颜色或动态灯效会使颜色本身影响档位。

桥接首次接管时先连续降七档，再升到目标档。后续按档位差调整，滑块稳定后才发送命令。实体 Fn 调亮度会让档位估算失准，重启桥接可重新对齐。HID 回包确认键盘接受命令。

运行 `.\Run-Bridge.ps1 -CheckMap` 可检查全部 256 个输入。原型曾在 HMD 模式下用 Windows 滑块实测 100% → 0% → 100%，两段各发送七条命令并收到回包。两个端点再按对应的 Fn 升降档键，副屏亮度均无变化。

LampArray 描述符来自 [Microsoft ArduinoHidForWindows](https://github.com/microsoft/ArduinoHidForWindows/tree/deb7e5e20d96bab5571ee2629d634375002f5513)，许可证见 [LICENSE-Microsoft.txt](LICENSE-Microsoft.txt)。
