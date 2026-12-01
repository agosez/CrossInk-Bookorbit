#pragma once

class GfxRenderer;
class MappedInputManager;
class WebServer;

// The portal's Home Screen page: the BookOrbit Home's pages and custom layouts as JSON,
// saved back whole by the store's own rules, and a page drawn by the device itself for
// the preview. Everything named comes from the firmware, in the device's language.
namespace BookOrbitHomePagesApi {

// GET /api/home-pages. canPreview says whether this server can draw a preview, canRefresh
// whether it can reach the BookOrbit server.
void sendPages(WebServer& server, bool canPreview, bool canRefresh);

// POST /api/home-pages: 400 with the reason when the pages break a rule.
void receivePages(WebServer& server);

// POST /api/home-pages/preview?page=N, with the pages as POST /api/home-pages takes them:
// the page drawn into the framebuffer under the render lock, sent as a 1-bit BMP. The
// screen keeps showing what it showed; its owner repaints the framebuffer afterwards.
void sendPreview(WebServer& server, GfxRenderer& renderer, const MappedInputManager& input);

// POST /api/home-pages/refresh-lists: the server's collections and SmartScopes saved
// again, as Refresh lists does on the device, then sent as GET's "options" are. The TLS
// session runs beside the web server: the caller frees what it can first.
void refreshLists(WebServer& server);

// Once after the portal saved the pages: Home then fetches the shelves they list new.
bool takeSavedFromPortal();

}  // namespace BookOrbitHomePagesApi
