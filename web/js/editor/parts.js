"use strict";

const ASPECTS = [
  { id: "background", title: "Background", mode: "single",
    sub: "One picture or video for the home screen.",
    filter: a => (a.kind === "image" || a.kind === "video" || a.kind === "texture") && BG_RE.test(a.path), accept: "image/*,video/*" },
  { id: "icons", title: "Other icons", mode: "tiles",
    sub: "Icons in the console's own screens.",
    filter: a => isImage(a) && ICON_RE.test(a.path) && !BG_RE.test(a.path) && !ANIM_RE.test(a.path), accept: "image/*,.svg" },
  { id: "music", title: "Home music", mode: "music",
    sub: "The home screen's music." },
  { id: "sounds", title: "Sounds", mode: "rows",
    sub: "Any audio file, matched to each sound's loudness.",
    filter: a => a.kind === "audio" && a.path !== HOME_MUSIC, accept: "audio/*,.wav,.at9" },
  { id: "fonts", title: "Fonts", mode: "rows",
    sub: "The home screen's and Settings' text. Use a TTF or OTF font.",
    filter: a => a.kind === "font", accept: ".ttf,.otf" },
  { id: "animations", title: "Animations", mode: "rows",
    sub: "This list takes a still picture, or an animated PNG of the same size. The interface's icons, below it, take any picture and can make it move.",
    filter: a => a.kind === "image" && ANIM_RE.test(a.path), accept: "image/png,.png,.apng" },
  { id: "video", title: "Video", mode: "rows",
    sub: "The console's other clips. Use an MP4 in H.264, or HEVC for the setup clips.",
    filter: a => a.kind === "video" && !BG_RE.test(a.path), accept: "video/mp4,.mp4,.m4v" },
  { id: "appearance", title: "Appearance themes", mode: "rows",
    sub: "The artwork and colours of the PlayStation, PlayStation 2, 3 and 4 looks in Settings > System > Appearance > Appearance and Sound.",
    filter: a => APPEARANCE_RE.test(a.path), accept: "image/*" },
  { id: "textures", title: "Textures", mode: "rows",
    sub: "The interface's other pictures. Any image is fitted to size.",
    filter: a => a.kind === "texture" && !BG_RE.test(a.path) && !isTitlePicture(a.path) && !APPEARANCE_RE.test(a.path), accept: "image/*" },
  { id: "tiles", title: "Home screen tiles", mode: "systiles",
    sub: "The console's own tiles, such as PlayStation Store.",
    filter: a => a.kind === "image" && !!tileTitle(a.path), accept: "image/*" },
  /* a view onto the interface file (no filter: its Reset is per icon, never the whole file) */
  { id: "control-center", title: "Control Center", mode: "cc",
    sub: "Pick an icon to use your own picture." },
  { id: "titles", title: "Games and apps", mode: "titles",
    sub: "The icons and pictures of what is installed, homebrew too.",
    filter: a => titlesOf(a.path).length > 0 && (a.kind === "image" || a.kind === "texture"), accept: "image/*" },
  { id: "interface", title: "Interface icons", mode: "rco",
    sub: "Icons, buttons and symbols in the menus, and the shape of their corners.",
    filter: a => a.kind === "rco" && !(state.rco && state.rco.get(a.path) === null) },
  { id: "images", title: "Other images", mode: "tiles",
    sub: "Every other picture that can be changed.",
    filter: a => isImage(a) && !ICON_RE.test(a.path) && !BG_RE.test(a.path) && !ANIM_RE.test(a.path) && !isTitlePicture(a.path), accept: "image/*,.svg" },
];
/* A changed row has a blue dot before its name (.row-item.replaced), as in the list of parts; said in words here. */
const CHANGED = `<span class="visually-hidden">, changed</span>`;
const aspectById = id => ASPECTS.find(a => a.id === id);

function aspectAssets(asp) { return asp.filter ? (state.assets || []).filter(asp.filter) : []; }
function aspectReplaced(asp) {
  if (asp.mode === "music") return (themeById(state.editId) || {}).music || state.files.has(HOME_MUSIC) ? 1 : 0;
  return aspectAssets(asp).filter(a => state.files.has(a.path)).length;
}
function aspectFlags() { return state.choices.sections || {}; }
function aspectOn(asp) { return aspectReplaced(asp) > 0 || !!aspectFlags()[asp.id]; }
function setAspectFlag(asp, on) {
  if (!!aspectFlags()[asp.id] === on) return;
  setChoice(c => {
    const f = c.sections = c.sections || {};
    if (on) f[asp.id] = 1; else delete f[asp.id];
    if (!Object.keys(f).length) delete c.sections;
  });
}
