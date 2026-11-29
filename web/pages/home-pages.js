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
let previewTimer = 0;
let previewRequest = 0;
let previewUrl = '';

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
const sizeName = (columns, rows) => columns + '×' + rows;
const tilesOf = layout => layout >= CUSTOM ? layouts[layout - CUSTOM] || [] : data.builtIn[layout].tiles;
const layoutName = layout =>
  layout >= CUSTOM ? data.customFormat.replace('%d', layout - CUSTOM + 1) : data.builtIn[layout].name;
const pageName = (page, index) =>
  index === 0 ? data.templates[0]
    : page.name || (page.template === 3 ? data.pageFormat.replace('%d', index + 1) : data.templates[page.template]);
const inUse = index => pages.some(page => page.custom && page.layout === CUSTOM + index);
const padSlots = slots => Array.from({ length: 16 }, (_, i) => Object.assign({ w: 0 }, slots[i]));
const fromDefault = template => ({
  layout: data.defaults[template].layout,
  slots: padSlots(data.defaults[template].slots),
});

function changed(preview = true) {
  $('hpSave').disabled = false;
  if (preview) schedulePreview();
}

function body() {
  return JSON.stringify({
    pages: pages.map(page => ({
      template: page.template,
      custom: page.custom,
      name: page.name,
      layout: page.layout,
      slots: page.custom ? page.slots.slice(0, tilesOf(page.layout).length) : [],
    })),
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
    const [column, row, columns, rows] = tile;
    const node = el('div', {
      class: 'hp-slot',
      style: `grid-column:${column + 1}/span ${columns};grid-row:${row + 1}/span ${rows}`,
    }, el('span', { class: 'hp-size' }, sizeName(columns, rows)));
    fill(node, index);
    plan.append(node);
  });
  return plan;
}

function renderTabs() {
  const tabs = el('div', { class: 'hp-tabs' }, pages.map((page, index) =>
    el('button', {
      class: 'hp-tab' + (index === current ? ' on' : ''),
      onclick: () => { current = index; renderPage(); schedulePreview(); },
    }, pageName(page, index))));
  if (pages.length < data.limits.pages) {
    const template = el('select', {}, [3, 1, 2].map(t => el('option', { value: t }, data.templates[t])));
    const name = el('input', { type: 'text', maxlength: data.limits.name, placeholder: 'Name' });
    tabs.append(el('span', { class: 'hp-add' }, template, name, el('button', {
      class: 'btn-small btn-add',
      onclick: () => {
        const t = +template.value;
        pages.splice(current + 1, 0, Object.assign({ template: t, custom: false, name: name.value.trim() },
          fromDefault(t)));
        current++;
        renderPage();
        changed();
      },
    }, 'Add page')));
  }
  return tabs;
}

function renderPage() {
  const page = pages[current];
  const tiles = tilesOf(page.layout);
  const layoutSelect = el('select', {
    onchange: () => { page.layout = +layoutSelect.value; page.custom = true; renderPage(); changed(); },
  }, data.builtIn.map((layout, id) => el('option', { value: id, selected: id === page.layout }, layout.name)),
  layouts.map((tilesOfLayout, index) => tilesOfLayout.length
    ? el('option', { value: CUSTOM + index, selected: CUSTOM + index === page.layout }, layoutName(CUSTOM + index))
    : null));
  const actions = el('div', { class: 'hp-row' });
  if (current > 0) {
    const name = el('input', {
      type: 'text', maxlength: data.limits.name, value: page.name, placeholder: pageName({ ...page, name: '' }, current),
      oninput: () => { page.name = name.value.trim(); changed(false); },
      onchange: () => renderPage(),
    });
    actions.append(el('label', {}, 'Name ', name));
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
        renderPage();
        changed();
      },
    }, 'Delete page'));
  }
  const preview = data.preview ? el('div', { class: 'hp-preview' },
    el('img', { id: 'hpPreview', alt: 'The page as the device draws it' }),
    el('div', { class: 'hp-note', id: 'hpPreviewNote' }, 'The device draws the page with its own data.')) : null;
  $('hpBody').replaceChildren(renderTabs(), actions,
    el('div', { class: 'hp-split' },
      el('div', {}, el('label', { class: 'hp-row' }, 'Layout ', layoutSelect),
        grid(tiles, (node, index) => node.append(slotSelect(page, page.slots[index])))),
      preview));
  if (preview && previewUrl) $('hpPreview').src = previewUrl;
  renderLayouts();
}

// The device's own rules: a tile snaps onto its column grid and above the last row, and
// replaces those it overlaps.
function placeTile(tiles, column, row, columns, rows) {
  const left = columns >= COLUMNS ? 0 : column - column % columns;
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
  const chips = el('div', { class: 'hp-tabs' }, layouts.map((tiles, index) => tiles.length
    ? el('button', {
      class: 'hp-tab' + (index === drawn ? ' on' : ''),
      onclick: () => { drawn = index; cell = -1; renderLayouts(); },
    }, layoutName(CUSTOM + index)) : null));
  const free = layouts.findIndex(tiles => !tiles.length);
  if (free >= 0) {
    chips.append(el('button', {
      class: 'btn-small btn-add',
      title: 'Starts from the layout of the page selected above',
      onclick: () => {
        layouts[free] = tilesOf(pages[current].layout).map(tile => tile.slice());
        drawn = free;
        cell = -1;
        renderPage();
        changed(false);
      },
    }, 'New layout'));
  }
  const parts = [chips];
  if (drawn >= 0 && layouts[drawn].length) {
    const tiles = layouts[drawn];
    const draw = el('div', { class: 'hp-grid hp-draw' });
    for (let index = 0; index < COLUMNS * ROWS; index++) {
      const column = index % COLUMNS;
      const row = Math.floor(index / COLUMNS);
      draw.append(el('button', {
        class: 'hp-cell' + (index === cell ? ' on' : ''),
        style: `grid-column:${column + 1};grid-row:${row + 1}`,
        'aria-label': 'Cell ' + (column + 1) + ', ' + (row + 1),
        onclick: () => { cell = index; renderLayouts(); },
      }));
    }
    tiles.forEach(([column, row, columns, rows]) => draw.append(el('div', {
      class: 'hp-slot hp-tile',
      style: `grid-column:${column + 1}/span ${columns};grid-row:${row + 1}/span ${rows}`,
    }, el('span', { class: 'hp-size' }, sizeName(columns, rows)))));
    const edit = tilesNext => { layouts[drawn] = tilesNext; renderPage(); changed(inUse(drawn)); };
    const tools = el('div', { class: 'hp-row' });
    if (cell >= 0) {
      const column = cell % COLUMNS;
      const row = Math.floor(cell / COLUMNS);
      SIZES.forEach(([columns, rows]) => tools.append(el('button', {
        class: 'btn-small btn-delete',
        onclick: () => edit(placeTile(tiles, column, row, columns, rows)),
      }, sizeName(columns, rows))));
      const at = tiles.findIndex(([c, r, w, h]) => column >= c && column < c + w && row >= r && row < r + h);
      if (at >= 0 && tiles.length > 1) {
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
      disabled: used,
      title: used ? 'A page uses this layout' : false,
      onclick: () => { layouts[drawn] = []; drawn = -1; renderPage(); changed(false); },
    }, 'Delete layout'));
    parts.push(draw, tools);
  }
  $('hpLayoutBody').replaceChildren(...parts);
}

function schedulePreview() {
  if (!data || !data.preview) return;
  clearTimeout(previewTimer);
  previewTimer = setTimeout(preview, 600);
}

// Only the latest request's image is shown: an older one answering late is dropped.
async function preview() {
  const request = ++previewRequest;
  const note = $('hpPreviewNote');
  if (note) note.textContent = 'Drawing…';
  try {
    const response = await fetch('/api/home-pages/preview?page=' + current, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: body() });
    if (!response.ok) throw new Error(await response.text());
    const image = await response.blob();
    if (request !== previewRequest) return;
    if (previewUrl) URL.revokeObjectURL(previewUrl);
    previewUrl = URL.createObjectURL(image);
    $('hpPreview').src = previewUrl;
    $('hpPreviewNote').textContent = 'The device draws the page with its own data.';
  } catch (error) {
    if (request === previewRequest && $('hpPreviewNote')) $('hpPreviewNote').textContent = String(error.message);
  }
}

async function save() {
  $('hpSave').disabled = true;
  try {
    const response = await fetch('/api/home-pages', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: body() });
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
  layouts = data.layouts;
  $('hpTheme').hidden = data.theme;
  $('hpLayouts').hidden = false;
  $('hpSave').addEventListener('click', save);
  renderPage();
  schedulePreview();
}

load();
