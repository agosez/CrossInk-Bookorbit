// The BookOrbit Home's pages and layouts, as /api/home-pages describes them. The device
// names everything in its own language and checks every rule again on save.
const COLUMNS = 4;
const ROWS = 6;
const CUSTOM = 128;
const SIZES = [[1, 1], [2, 1], [4, 1], [2, 2], [4, 2]];
let data = null;
let pages = [];
let layouts = [];
let current = 0;
let drawn = -1;
let cell = -1;
let refreshing = false;
let previewBusy = false;
let previewTimer = 0;
let previewRequest = 0;
let previewUrl = '';
let previewError = '';

const $ = id => document.getElementById(id);
const el = (tag, attrs, ...children) => {
  const node = document.createElement(tag);
  Object.entries(attrs || {}).forEach(([key, value]) => {
    if (key.startsWith('on')) node.addEventListener(key.slice(2), value);
    else if (value !== false && value != null) node.setAttribute(key, value === true ? '' : value);
  });
  children.flat().forEach(child => child != null && node.append(child));
  return node;
};
const span = (column, row, columns, rows) =>
  `grid-column:${column + 1}/span ${columns};grid-row:${row + 1}/span ${rows}`;
const sizeName = (columns, rows) => columns + '×' + rows;
const tilesOf = layout => layout >= CUSTOM ? (layouts[layout - CUSTOM] || { tiles: [] }).tiles : data.builtIn[layout].tiles;
const customName = index => data.customFormat.replace('%d', index + 1);
const layoutName = layout =>
  layout >= CUSTOM ? layouts[layout - CUSTOM].name || customName(layout - CUSTOM) : data.builtIn[layout].name;
const templateName = (page, index) =>
  page.template === 3 ? data.pageFormat.replace('%d', index + 1) : data.templates[page.template];
const pageName = (page, index) => index === 0 ? data.templates[0] : page.name || templateName(page, index);
const inUse = index => pages.some(page => page.custom && page.layout === CUSTOM + index);
// Names read the same whatever their case, as on the device.
const sameName = (a, b) => a.toLowerCase() === b.toLowerCase();
// The other page's name that this page's reads as; none when it stands apart.
const pageTwin = index => {
  const name = pageName(pages[index], index);
  const twin = pages.findIndex((page, other) => other !== index && sameName(pageName(page, other), name));
  return twin >= 0 ? pageName(pages[twin], twin) : '';
};
const pageClash = index => Boolean(pageTwin(index));
// A layout's own name against the built-in ones and the other four's, the free ones'
// numbers included: the device would call a new layout there by its number.
const layoutTwin = index => {
  const name = layouts[index].name;
  if (!name || !layouts[index].tiles.length) return '';
  const names = data.builtIn.map(layout => layout.name)
    .concat(layouts.map((_, other) => other !== index ? layoutName(CUSTOM + other) : ''));
  return names.find(other => other && sameName(other, name)) || '';
};
const layoutClash = index => Boolean(layoutTwin(index));
// A name a field takes: trimmed, and none when it is the default one, which follows the
// device's language.
const ownName = (value, standard) => {
  const name = value.trim();
  return name === standard ? '' : name;
};
// Shows on the field, then under it, why the name cannot be saved.
function markClash(input, note, clash, message) {
  input.classList.toggle('hp-bad', clash);
  input.setAttribute('aria-invalid', clash ? 'true' : 'false');
  note.hidden = !clash;
  note.textContent = clash ? message : '';
}
// A page on a layout whose tiles were all removed: the device refuses it.
const blank = page => page.custom && !tilesOf(page.layout).length;
const padSlots = slots => Array.from({ length: 16 }, (_, i) => Object.assign({ w: 0 }, slots[i]));
const fromDefault = template => ({
  layout: data.defaults[template].layout,
  slots: padSlots(data.defaults[template].slots),
});

function changed(preview = true) {
  $('hpSave').disabled = false;
  if (preview) schedulePreview();
}

// What the device saves. A preview draws a single page, so the others go as their
// templates while one of them has no tiles to show.
function body(forPreview) {
  return JSON.stringify({
    pages: pages.map(page => forPreview && blank(page)
      ? { template: page.template, custom: false, name: page.name }
      : {
        template: page.template,
        custom: page.custom,
        name: page.name,
        layout: page.layout,
        slots: page.custom ? page.slots.slice(0, tilesOf(page.layout).length) : [],
      }),
    layouts,
  });
}

// A slot's choice: a widget, a shelf of a kind without a list, or one of the
// collections and SmartScopes the device last fetched.
function slotSelect(page, slot) {
  const value = slot.w === data.shelfWidget
    ? (slot.s.k < 3 ? 'k' + slot.s.k
      : 'o' + data.options.findIndex(o => o.k === slot.s.k && o.i === slot.s.i))
    : 'w' + slot.w;
  const select = el('select', {
    onchange: () => {
      const choice = select.value;
      page.custom = true;
      if (choice[0] === 'w') Object.assign(slot, { w: +choice.slice(1), s: undefined });
      else if (choice[0] === 'k') Object.assign(slot, { w: data.shelfWidget, s: { k: +choice.slice(1), i: '', n: '' } });
      else if (choice !== 'o-1') {
        const option = data.options[+choice.slice(1)];
        Object.assign(slot, { w: data.shelfWidget, s: { k: option.k, i: option.i, n: option.n } });
      }
      renderPage();
      changed();
    },
  });
  const group = (label, options) => el('optgroup', { label }, options);
  const option = (key, label) => el('option', { value: key, selected: key === value }, label);
  select.append(
    group('Widgets', data.widgets.map(w => option('w' + w.id, w.name))),
    group('Shelves', data.shelfKinds.slice(0, 3).map((name, kind) => option('k' + kind, name))),
    ...[3, 4].map(kind => group(data.shelfKinds[kind], data.options
      .map((o, index) => o.k === kind ? option('o' + index, o.n || o.i) : null).filter(Boolean))));
  // A shelf the lists no longer name keeps its place until changed.
  if (value === 'o-1') select.append(option('o-1', slot.s.n || slot.s.i));
  return select;
}

function grid(tiles, fill) {
  const plan = el('div', { class: 'hp-grid' });
  tiles.forEach((tile, index) => {
    const node = el('div', { class: 'hp-slot', style: span(...tile) },
      el('span', { class: 'hp-size' }, sizeName(tile[2], tile[3])));
    fill(node, index);
    plan.append(node);
  });
  return plan;
}

// The number that sets the page's name apart, "Library 2", as the device numbers it.
function keepNameApart(index) {
  const page = pages[index];
  if (!pageClash(index)) return;
  const base = Array.from(pageName(page, index)).slice(0, data.limits.name - 2).join('');
  for (let number = 2; number <= data.limits.pages && pageClash(index); number++) page.name = base + ' ' + number;
}
// A page called by its number takes another one when moved, or when a page before it
// goes: the device then numbers the name another page has.
const keepNamesApart = () => pages.forEach((_, index) => index > 0 && keepNameApart(index));

// The device's default three pages, without a layout of the user's own.
const defaultPages = () => [0, 1, 2].map(template =>
  Object.assign({ template, custom: false, name: '' }, fromDefault(template)));
const isDefault = () => pages.length === 3 && layouts.every(layout => !layout.tiles.length) &&
  pages.every((page, index) => page.template === index && !page.custom && !page.name);

async function restoreDefaults() {
  if (!await showWebConfirm('Replace every page and layout with the default pages? ' +
    'The device keeps its own until you save.')) return;
  pages = defaultPages();
  layouts = layouts.map(() => ({ name: '', tiles: [] }));
  current = 0;
  drawn = -1;
  cell = -1;
  renderPage();
  changed();
  showWebToast('Default pages back: Save to keep them');
}

function renderTabs() {
  const row = el('div', { class: 'hp-row' }, el('div', { class: 'hp-tabs' }, pages.map((page, index) =>
    el('button', {
      class: 'hp-tab' + (index === current ? ' on' : '') + (pageClash(index) ? ' hp-bad' : ''),
      onclick: () => { current = index; renderPage(); schedulePreview(); },
    }, pageName(page, index)))));
  if (pages.length < data.limits.pages) {
    const template = el('select', { 'aria-label': 'New page' },
      [3, 1, 2].map(t => el('option', { value: t }, data.templates[t])));
    const name = el('input', { type: 'text', maxlength: data.limits.name, placeholder: 'Name' });
    row.append(el('span', { class: 'hp-inline hp-end' }, template, name, el('button', {
      class: 'btn-small btn-add',
      onclick: () => {
        const t = +template.value;
        pages.splice(current + 1, 0, Object.assign({ template: t, custom: false, name: '' }, fromDefault(t)));
        current++;
        pages[current].name = ownName(name.value, templateName(pages[current], current));
        keepNameApart(current);
        renderPage();
        changed();
      },
    }, 'Add page')));
  }
  return row;
}

// Every layout a page can take, drawn: the built-in ones, then the user's own.
function layoutPicker(page) {
  const choices = data.builtIn.map((_, id) => id)
    .concat(layouts.map((tiles, index) => CUSTOM + index)
      .filter(layout => tilesOf(layout).length || layout === page.layout));
  return el('div', { class: 'hp-picker', role: 'listbox', 'aria-label': 'Layout' }, choices.map(layout => {
    const chosen = layout === page.layout;
    return el('button', {
      class: 'hp-thumb' + (chosen ? ' on' : '') + (layout >= CUSTOM && layoutClash(layout - CUSTOM) ? ' hp-bad' : ''),
      role: 'option',
      'aria-selected': chosen ? 'true' : 'false',
      title: layoutName(layout),
      onclick: () => {
        if (chosen) return;
        page.layout = layout;
        page.custom = true;
        renderPage();
        changed();
      },
    }, el('span', { class: 'hp-mini' }, tilesOf(layout).map(tile => el('span', { style: span(...tile) }))),
    el('span', { class: 'hp-thumb-name' }, layoutName(layout)));
  }));
}

function renderPage() {
  const page = pages[current];
  const tiles = tilesOf(page.layout);
  const actions = el('div', { class: 'hp-row' });
  const clash = el('p', { class: 'hp-note hp-warn', role: 'alert', hidden: true });
  if (current > 0) {
    const standard = templateName(page, current);
    const name = el('input', {
      type: 'text', maxlength: data.limits.name, value: page.name, placeholder: standard,
      oninput: () => {
        page.name = ownName(name.value, standard);
        markClash(name, clash, pageClash(current), 'Another page is already called ' + pageTwin(current) + '.');
        changed(false);
      },
      onchange: () => { renderPage(); schedulePreview(); },
    });
    markClash(name, clash, pageClash(current), 'Another page is already called ' + pageTwin(current) + '.');
    const move = delta => {
      pages.splice(current + delta, 0, ...pages.splice(current, 1));
      current += delta;
      keepNamesApart();
      renderPage();
      changed();
    };
    const arrow = (delta, label, glyph, disabled) => el('button', {
      class: 'btn-small btn-outline hp-arrow', title: label, 'aria-label': label, disabled, onclick: () => move(delta),
    }, glyph);
    actions.append(el('label', { class: 'hp-inline' }, 'Name', name), el('span', { class: 'hp-inline' },
      arrow(-1, 'Move left', '←', current === 1), arrow(1, 'Move right', '→', current === pages.length - 1)));
  }
  if (page.custom) {
    actions.append(el('button', {
      class: 'btn-small btn-delete',
      onclick: () => { Object.assign(page, { custom: false }, fromDefault(page.template)); renderPage(); changed(); },
    }, 'Reset to ' + data.templates[page.template]));
  }
  if (current > 0) {
    actions.append(el('button', {
      class: 'btn-small btn-delete',
      onclick: async () => {
        if (!await showWebConfirm('Delete the page ' + pageName(page, current) + '?')) return;
        pages.splice(current, 1);
        current = Math.min(current, pages.length - 1);
        keepNamesApart();
        renderPage();
        changed();
      },
    }, 'Delete page'));
  }

  const editor = el('div', {}, el('h3', {}, 'Layout'), layoutPicker(page), el('h3', {}, 'Widgets'),
    tiles.length ? grid(tiles, (node, index) => node.append(slotSelect(page, page.slots[index])))
      : el('p', { class: 'hp-note hp-warn' }, layoutName(page.layout) + ' has no tiles yet: draw some below, or pick another layout.'));
  if (data.refresh) {
    const collections = data.options.filter(o => o.k === 3).length;
    const scopes = data.options.length - collections;
    editor.append(el('div', { class: 'hp-row' },
      el('span', { class: 'hp-note' }, `${data.shelfKinds[3]}: ${collections} · ${data.shelfKinds[4]}: ${scopes}`),
      el('button', {
        class: 'btn-small btn-outline hp-end',
        disabled: refreshing,
        title: 'Fetch the collections and SmartScopes from the BookOrbit server again',
        onclick: refreshLists,
      }, refreshing ? 'Refreshing…' : 'Refresh lists')));
  }
  const preview = data.preview ? el('div', { class: 'hp-preview' },
    el('div', { class: 'hp-shot' },
      el('img', { id: 'hpPreview', alt: 'The page as the device draws it', hidden: !previewUrl }),
      el('div', { class: 'hp-busy', id: 'hpBusy', hidden: !previewBusy }, el('span', { class: 'loader' }))),
    el('div', { class: 'hp-note' + (previewError ? ' hp-warn' : ''), id: 'hpPreviewNote' },
      previewError || 'The device draws the page with its own data.')) : null;
  $('hpBody').replaceChildren(renderTabs(), actions, clash, el('div', { class: 'hp-split' }, editor, preview));
  if (preview && previewUrl) $('hpPreview').src = previewUrl;
  $('hpRestore').disabled = isDefault();
  renderLayouts();
}

// The device's own rules: a tile starts on its cell, shifted back left of the last column
// and above the last row when it would pass them, and replaces those it overlaps.
function placeTile(tiles, column, row, columns, rows) {
  const left = Math.min(column, COLUMNS - columns);
  const top = Math.min(row, ROWS - rows);
  const covers = ([c, r, w, h]) => c < left + columns && left < c + w && r < top + rows && top < r + h;
  const kept = tiles.filter(tile => !covers(tile));
  if (kept.length >= data.limits.slots) {
    showWebToast('A layout holds at most ' + data.limits.slots + ' tiles', true);
    return tiles;
  }
  kept.push([left, top, columns, rows]);
  return kept.sort((a, b) => a[1] - b[1] || a[0] - b[0]);
}

function renderLayouts() {
  // A new layout starts empty and only counts once it has a tile.
  const shown = layouts.map((layout, index) => layout.tiles.length || index === drawn || inUse(index));
  const chips = el('div', { class: 'hp-tabs' }, layouts.map((_, index) => shown[index]
    ? el('button', {
      class: 'hp-tab' + (index === drawn ? ' on' : '') + (layoutClash(index) ? ' hp-bad' : ''),
      onclick: () => { drawn = index; cell = -1; renderLayouts(); },
    }, layoutName(CUSTOM + index)) : null));
  const top = el('div', { class: 'hp-row' }, shown.some(Boolean) ? chips : null);
  const free = layouts.findIndex((_, index) => !shown[index]);
  if (free >= 0) {
    top.append(el('button', {
      class: 'btn-small btn-add',
      onclick: () => { drawn = free; cell = -1; renderLayouts(); },
    }, 'New layout'));
  }
  const parts = [top];
  if (drawn >= 0) {
    const layout = layouts[drawn];
    const tiles = layout.tiles;
    const clash = el('p', { class: 'hp-note hp-warn', role: 'alert', hidden: true });
    const clashMessage = () => 'Another layout is already called ' + layoutTwin(drawn) + '.';
    const name = el('input', {
      type: 'text', maxlength: data.limits.name, value: layout.name, placeholder: customName(drawn),
      oninput: () => {
        layout.name = ownName(name.value, customName(drawn));
        markClash(name, clash, layoutClash(drawn), clashMessage());
        changed(false);
      },
      // The pages' pickers show the new name; the preview draws no layout's name.
      onchange: () => renderPage(),
    });
    markClash(name, clash, layoutClash(drawn), clashMessage());
    parts.push(el('div', { class: 'hp-row' }, el('label', { class: 'hp-inline' }, 'Name', name)), clash);
    const covering = (column, row) =>
      tiles.findIndex(([c, r, w, h]) => column >= c && column < c + w && row >= r && row < r + h);
    const draw = el('div', { class: 'hp-grid hp-draw' });
    for (let index = 0; index < COLUMNS * ROWS; index++) {
      const column = index % COLUMNS;
      const row = Math.floor(index / COLUMNS);
      draw.append(el('button', {
        class: 'hp-cell' + (covering(column, row) >= 0 ? ' hp-covered' : '') + (index === cell ? ' on' : ''),
        style: span(column, row, 1, 1),
        'aria-label': 'Cell ' + (column + 1) + ', ' + (row + 1),
        onclick: () => { cell = index; renderLayouts(); },
      }));
    }
    tiles.forEach(tile => draw.append(el('div', { class: 'hp-slot hp-tile', style: span(...tile) },
      el('span', { class: 'hp-size' }, sizeName(tile[2], tile[3])))));
    const edit = next => { layout.tiles = next; renderPage(); changed(inUse(drawn)); };
    const tools = el('div', { class: 'hp-row' });
    if (cell >= 0) {
      const column = cell % COLUMNS;
      const row = Math.floor(cell / COLUMNS);
      SIZES.forEach(([columns, rows]) => tools.append(el('button', {
        class: 'btn-small btn-outline',
        onclick: () => edit(placeTile(tiles, column, row, columns, rows)),
      }, sizeName(columns, rows))));
      const at = covering(column, row);
      if (at >= 0) {
        tools.append(el('button', {
          class: 'btn-small btn-delete',
          onclick: () => edit(tiles.filter((_, index) => index !== at)),
        }, 'Remove the tile'));
      }
    } else {
      tools.append(el('span', { class: 'hp-note' }, 'Select a cell.'));
    }
    const used = inUse(drawn);
    tools.append(el('button', {
      class: 'btn-small btn-delete hp-end',
      disabled: !tiles.length,
      onclick: () => { cell = -1; edit([]); },
    }, 'Clear'), el('button', {
      class: 'btn-small btn-delete',
      disabled: used,
      title: used ? 'A page uses this layout' : false,
      onclick: () => { layouts[drawn] = { name: '', tiles: [] }; drawn = -1; renderPage(); changed(false); },
    }, 'Delete layout'));
    parts.push(draw, tools);
  }
  $('hpLayoutBody').replaceChildren(...parts);
}

function showPreviewState() {
  const busy = $('hpBusy');
  if (busy) busy.hidden = !previewBusy;
  const note = $('hpPreviewNote');
  if (!note) return;
  note.textContent = previewError || 'The device draws the page with its own data.';
  note.setAttribute('class', 'hp-note' + (previewError ? ' hp-warn' : ''));
}

// The image goes under a veil as soon as it no longer shows the page, until the
// device's drawing of the latest change arrives.
function schedulePreview() {
  if (!data || !data.preview) return;
  clearTimeout(previewTimer);
  previewBusy = true;
  previewError = '';
  showPreviewState();
  previewTimer = setTimeout(preview, 600);
}

// Only the latest request's image is shown: an older one answering late is dropped.
async function preview() {
  const request = ++previewRequest;
  const page = pages[current];
  if (blank(page)) {
    previewBusy = false;
    previewError = 'Draw a tile in ' + layoutName(page.layout) + ' to see this page.';
    showPreviewState();
    return;
  }
  try {
    const response = await fetch('/api/home-pages/preview?page=' + current,
      { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: body(true) });
    if (!response.ok) throw new Error(await response.text());
    const image = await response.blob();
    if (request !== previewRequest) return;
    if (previewUrl) URL.revokeObjectURL(previewUrl);
    previewUrl = URL.createObjectURL(image);
    $('hpPreview').src = previewUrl;
    $('hpPreview').hidden = false;
    previewError = '';
  } catch (error) {
    if (request !== previewRequest) return;
    previewError = String(error.message || 'The preview failed');
  }
  previewBusy = false;
  showPreviewState();
}

// The device asks the BookOrbit server, as Refresh lists does in Customize.
async function refreshLists() {
  refreshing = true;
  renderPage();
  try {
    const response = await fetch('/api/home-pages/refresh-lists', { method: 'POST' });
    if (!response.ok) throw new Error(await response.text());
    data.options = (await response.json()).options;
    showWebToast('Lists refreshed');
  } catch (error) {
    showWebToast(error.message || 'Refreshing failed', true);
  }
  refreshing = false;
  renderPage();
}

async function save() {
  const index = pages.findIndex(blank);
  if (index >= 0) {
    showWebToast(pageName(pages[index], index) + ' uses ' + layoutName(pages[index].layout) +
      ', which has no tiles', true);
    return;
  }
  const page = pages.findIndex((_, other) => pageClash(other));
  if (page >= 0) {
    showWebToast('Two pages are called ' + pageTwin(page) + ': rename one', true);
    return;
  }
  const layout = layouts.findIndex((_, other) => layoutClash(other));
  if (layout >= 0) {
    showWebToast('Another layout is already called ' + layoutTwin(layout) + ': rename ' +
      layoutName(CUSTOM + layout), true);
    return;
  }
  $('hpSave').disabled = true;
  try {
    const response = await fetch('/api/home-pages',
      { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: body(false) });
    const message = await response.text();
    if (!response.ok) throw new Error(message);
    showWebToast('Saved: Home shows the pages next time it opens');
  } catch (error) {
    $('hpSave').disabled = false;
    showWebToast(error.message || 'Saving failed', true);
  }
}

async function load() {
  try {
    const response = await fetch('/api/home-pages');
    if (!response.ok) throw new Error(response.status + ' ' + response.statusText);
    data = await response.json();
  } catch (error) {
    $('hpBody').textContent = 'Cannot read the Home pages: ' + error.message;
    return;
  }
  pages = data.pages.map(page => Object.assign({}, page, { slots: padSlots(page.slots) }));
  layouts = data.layouts.map(layout => ({ name: layout.name, tiles: layout.tiles }));
  $('hpTheme').hidden = data.theme;
  $('hpLayouts').hidden = false;
  $('hpSave').addEventListener('click', save);
  $('hpRestore').addEventListener('click', restoreDefaults);
  renderPage();
  schedulePreview();
}

load();
