// Package webview provides the browser views shown by App.WebView.
package webview

import "github.com/AbsintheLab/gui/internal/web"

// View is a page in a browser that lives apart from the element showing it, so it survives
// Navigate. Create it once, show it with Apply and Close it when done.
type View = web.View

// Options are fixed when the native view is created.
type Options = web.Options

// New creates a view that loads url when it first goes on screen. Pass nil for the default options.
func New(url string, opts *Options) *View {
	return web.New(url, opts)
}
