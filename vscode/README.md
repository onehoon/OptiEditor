# OptiEditor for VS Code

OptiEditor adds a favorites panel for editing values in the active OptiScaler 0.10 `OptiScaler.ini`. It supports local VS Code desktop documents on Windows, Linux, and macOS, and requires VS Code 1.106 or later. The normal INI text editor remains open beside the panel.

## Install

Download `OptiEditor-VSCode.vsix` from an OptiEditor GitHub Release. In VS Code, choose **Extensions → ... → Install from VSIX...**, or run:

```sh
code --install-extension OptiEditor-VSCode.vsix
```

Updates are installed manually by installing a newer VSIX from a later GitHub Release. This extension is distributed only as a VSIX; it is not published to an extension marketplace.

## Use

Open a local `OptiScaler.ini`, then choose **OptiEditor: Open Favorites** from the Command Palette or use the editor title action. If the secondary sidebar is hidden, the command opens it. The panel follows the active editor and is inactive for other files. Use **OptiEditor: Add Current Key to Favorites** while the caret is on a setting, or use the panel's **Actions → Add keys** picker. Select a menu value to update the live buffer; typed values are committed with Enter. **Save** validates all staged values together and saves the same document. Removing a favorite does not remove its INI key.

The panel is for OptiScaler 0.10 only. It does not detect installations, modify game files, or replace the regular text editor. Close games before editing `OptiScaler.ini`.
