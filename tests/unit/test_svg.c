#include "../../src/svg.c"

#include "unit.h"

#define NS " xmlns=\"http://www.w3.org/2000/svg\""
static char why[256];
static int svg(const char *s) { size_t n = strlen(s); uint8_t *b = malloc(n + 1); memcpy(b, s, n); why[0] = 0; int rc = svg_check_mem(b, n, why, sizeof(why)); free(b); return rc; }
static int in(const char *inner) { char b[70000]; snprintf(b, sizeof(b), "<svg" NS ">%s</svg>", inner); return svg(b); }

static void
allowed(void) {
  static const char *const all[] = {
    "", "<path d=\"M0 0\"/>", "<g><g/></g>", "<!-- a - b -->", "<title>a &amp; &#65;&#x42; \xc3\xa9 \xe3\x81\x82 \xf0\x9f\x98\x80</title>", "<desc>&#x20AC;&#x1F600;&#xe9;</desc>",
    "<path style=\"fill:red; stroke : rgb(1,2,3);;opacity:.5\"/>", "<path style=\"\"/>", "<path fill='url( #a )'/>", "<use href=\"#a\"/>", "<use xmlns:xlink=\"http://www.w3.org/1999/xlink\" xlink:href=\"#\xe3\x81\x82-1\"/>",
    "<style>.a{fill:red} #b , path { stroke:#fff }</style>", "<style type=\"text/css\">.a{}</style>", "<style> </style>", "<image href=\"data:image/png;base64,iVBORw0KGgo=\"/>", "<image href=\"data:image/jpeg;base64,/9j/\"/>",
    "<path style=\"fill:RGBA(1,2,3,.5)\"/>", "<path style=\"fill:hsl(1,2%,3%)\"/>", "<g xml:space=\"preserve\"/>" };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { if(in(all[i])) printf("  %s: %s\n", all[i], why); CHECK_INT(in(all[i]), 0); }
  CHECK_INT(svg("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!-- x --><svg" NS "/>\n"), 0);
  CHECK_INT(svg("\xef\xbb\xbf<svg" NS "/>"), 0);
}

static void
refused(void) {
  static const char *const all[] = {
    "<script>1</script>", "<foreignObject/>", "<a href=\"#a\"/>", "<animate/>", "<set/>", "<text>a</text>", "<svg/>", "<g onclick=\"x\"/>", "<g ONLOAD=\"x\"/>", "<g foo=\"1\"/>", "<use href=\"http://a/#b\"/>", "<use href=\"#\"/>", "<use href=\"#a b\"/>", "<use href=\"\"/>",
    "<image href=\"http://a/b.png\"/>", "<image href=\"data:image/svg+xml;base64,AA\"/>", "<image href=\"data:image/png;base64,\"/>", "<image href=\"data:image/png;base64,A\"A\"/>", "<image href=\"data:image/png;base64,&#65;*\"/>", "<path href=\"#a\"/>",
    "<path fill=\"url(http://a)\"/>", "<path fill=\"URL(//a)\"/>", "<path fill=\"&#117;rl(//a)\"/>", "<path fill=\"url(#a\"/>", "<path fill=\"url()\"/>", "<path style=\"fill:url(//a)\"/>", "<path style=\"fill:expression(1)\"/>", "<path style=\"behavior:red\"/>", "<path style=\"fill\"/>", "<path style=\"fill:'a'\"/>",
    "<path style=\"fill:a\\62\"/>", "<path style=\":red\"/>", "<path style=\"Fill:red\"/>", "<style>@import 'a'</style>", "<style>.a{fill:red</style>", "<style>.a fill</style>", "<style>.{}</style>", "<style>.a,{}</style>", "<style>*{}</style>", "<style>.a{fill:red}}</style>", "<style type=\"text/x\">.a{}</style>", "<style>.a,</style>", "<style>.a, </style>",
    "&nbsp;", "<title>&foo;</title>", "<title>&</title>", "<title>&#;</title>", "<title>&#x;</title>", "<title>&#0;</title>", "<title>&#xD800;</title>", "<title>&#x110000;</title>", "<title>&#99999999999;</title>", "<title>&#xg;</title>", "<title>&amp</title>",
    "<g>", "</g>", "<g></path>", "<g", "<g a", "<g d", "<g d=", "<g d=\"", "<g d=x/>", "<g d=\"1\" d=\"2\"/>", "<g d=\"1\"id=\"2\"/>", "<path d=\"<\"/>", "< g/>", "<1/>", "<!--", "<!-- a -- b -->", "<![CDATA[a]]>", "<?php ?>", "<!DOCTYPE a>", "\x01", "\x7f", "\xff", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe3\x81", "\xef\xbf\xbf",
    "<g xmlns=\"http://www.w3.org/1999/xhtml\"/>", "<use xmlns:xlink=\"x\" xlink:href=\"#a\"/>", "<x:g/>", "<g xml:space=\"x\"/>" };
  for(size_t i = 0; i < sizeof(all) / sizeof(*all); i++) { if(!in(all[i])) printf("  let in: %s\n", all[i]); CHECK_INT(in(all[i]), -1); CHECK(why[0] && strlen(why) < sizeof(why) - 1); }
  static const char *const whole[] = { "", " ", "a", "<g" NS "/>", "<svg/>", "<svg" NS "/><svg" NS "/>", "<svg" NS "/>a", "<!DOCTYPE svg><svg" NS "/>", "<!DOCTYPE svg [<!ENTITY a \"b\">]><svg" NS "/>", "<svg" NS ">", "<?xml version=\"1.0\" encoding=\"UTF-16\"?><svg" NS "/>", "<?xml version=\"1.1\"?><svg" NS "/>", "<?xml", " <?xml version=\"1.0\"?><svg" NS "/>" };
  for(size_t i = 0; i < sizeof(whole) / sizeof(*whole); i++) { if(!svg(whole[i])) printf("  let in: %s\n", whole[i]); CHECK_INT(svg(whole[i]), -1); }
  CHECK_INT(svg_check_mem((const uint8_t *)"<svg" NS ">\0</svg>", 48, why, sizeof(why)), -1);
}

static void
limits(void) {
  char b[60000];
  for(int deep = SVG_MAX_DEPTH - 2; deep <= SVG_MAX_DEPTH + 1; deep++) {
    b[0] = 0;
    for(int i = 0; i < deep; i++) strcat(b, "<g>");
    for(int i = 0; i < deep; i++) strcat(b, "</g>");
    int rc = in(b);
    if(deep == SVG_MAX_DEPTH - 2) CHECK_INT(rc, 0);
    if(deep == SVG_MAX_DEPTH + 1) CHECK_INT(rc, -1);
  }
  strcpy(b, "<path style=\"fill:"); size_t n = strlen(b);
  memset(b + n, 'a', 255); strcpy(b + n + 255, "\"/>"); CHECK_INT(in(b), 0);
  memset(b + n, 'a', 256); strcpy(b + n + 256, "\"/>"); CHECK_INT(in(b), -1);
  strcpy(b, "<"); memset(b + 1, 'a', 50000); strcpy(b + 50001, "/>"); CHECK_INT(in(b), -1); CHECK(strlen(why) < 200);   /* a name is cut in the message */
  strcpy(b, "<g"); for(int i = 0; i < 70; i++) sprintf(b + strlen(b), " a%d=\"1\"", i);
  strcat(b, "/>"); CHECK_INT(in(b), -1);
}

/* Cut anywhere, or any byte changed to any of these: said, never read past its end. */
static void
damaged(void) {
  static const char good[] = "<?xml version=\"1.0\"?><svg" NS " viewBox=\"0 0 9 9\"><!-- c --><style>.a{fill:red}</style><defs><mask id='m'/></defs><use href=\"#m\"/><path style=\"fill:url(#m)\" d=\"M0 0&#32;1\"/><title>\xe3\x81\x82&amp;</title></svg>";
  size_t n = sizeof(good) - 1;
  CHECK_INT(svg(good), 0);
  int let = 0;
  for(size_t k = 0; k < n; k++) { uint8_t *b = malloc(k + 1); memcpy(b, good, k); let += !svg_check_mem(b, k, why, sizeof(why)); free(b); }
  CHECK_INT(let, 0);
  static const char to[] = { 0, '<', '>', '&', ';', '"', '\'', '/', '#', '(', '{', '}', '-', '\x80', '\xf0', '\xff' };
  for(size_t k = 0; k < n; k++) for(size_t i = 0; i < sizeof(to); i++) { uint8_t *b = malloc(n); memcpy(b, good, n); b[k] = (uint8_t)to[i]; svg_check_mem(b, n, why, sizeof(why)); free(b); }
}

int main(void) { RUN(allowed); RUN(refused); RUN(limits); RUN(damaged); return unit_done(); }
