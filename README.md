# AbsintheLab/Gui
<p align="center">
    <img src="./img/gopher.png" alt="gopher" width="400">
</p>

## Quick start

### 1. Install the pkg
```bash
go get github.com/AbsintheLab/gui
```
### 2. Code example
```go
package main

import (
    "github.com/AbsintheLab/gui"
)

func main() {
    app := gui.Default()
    app.Start()
}
```