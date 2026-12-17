// Windows 네이티브(C++) 앱과 페이지를 잇는다. 같은 폴더의 다른 스크립트보다 먼저 들어간다.
//
// 1) 앱 호출: 다른 스크립트가 쓰는 window.flutter_inappwebview.callHandler(이름, …인자)를
//    WebView2 의 메시지(chrome.webview.postMessage)로 바꿔 보내고, 앱의 답을 Promise 로 돌려준다.
// 2) 창 단추(최소화·최대화·닫기): 제목 표시줄이 없으므로 페이지 오른쪽 위에 직접 그린다.
// 3) 창 옮기기·크기 조절: 머리말의 빈 곳을 끌면 창이 움직이고(두 번 누르면 최대화),
//    맨 위 가장자리를 끌면 창 크기가 바뀐다.
//
// 그려 넣는 것은 모두 마우스를 받지 않게(pointer-events: none) 해 두고 마우스 위치로만 판단한다.
// 페이지의 요소 찾기(theme.js 의 elementFromPoint)와 페이지의 동작을 건드리지 않기 위해서다.
(() => {
  if (window.__gmHost) return;
  const webview = window.chrome && window.chrome.webview;
  if (!webview) return;
  window.__gmHost = true;

  // ───────── 앱 호출 ─────────
  // 문서마다 다른 번호에서 시작한다: 페이지를 다시 불러오기 전에 보낸 요청(이미지 글자 인식 등)의
  // 늦은 답이 새 문서의 다른 요청에 잘못 붙지 않게 한다
  let seq = Math.floor(Math.random() * 1e12);
  const waiting = new Map();
  const call = (name, ...args) => new Promise((resolve) => {
    const id = ++seq;
    waiting.set(id, resolve);
    try {
      webview.postMessage({ id, name, args });
    } catch (e) {
      waiting.delete(id);
      resolve(null);
    }
  });

  webview.addEventListener('message', (e) => {
    const m = e.data;
    if (!m || typeof m !== 'object') return;
    if (m.id) {
      const done = waiting.get(m.id);
      waiting.delete(m.id);
      if (done) done(m.result === undefined ? null : m.result);
    } else if (m.event === 'maximized') {
      setMaximized(m.value === true);
    }
  });

  window.flutter_inappwebview = {
    callHandler(name, ...args) {
      // 머리말의 모습(theme.js)은 창 단추와 손잡이에도 쓴다
      if (name === 'gmTheme') onTheme(...args);
      return call(name, ...args);
    },
  };

  // ───────── 상태 ─────────
  const BUTTON = 30;         // 창 단추 하나의 너비와 높이
  const EDGE = 4;            // 맨 위 가장자리(크기 조절)의 높이
  const CORNER = 8;          // 위 모서리의 너비
  const STRIP = 40;          // 머리말이 없는 화면에서 손잡이로 쓰는 맨 위 띠의 높이
  const SPLASH_LIMIT = 12000; // 시작 화면이 이보다 오래가면 창 단추를 그냥 보여 준다
  const NAMES = ['min', 'max', 'close'];

  let dark = window.matchMedia('(prefers-color-scheme: dark)').matches;
  let headerHeight = 0;
  let spans = [];
  let splash = false;
  let pageReady = false;  // 페이지가 머리말 모습을 알려 왔다
  let shown = false;      // 창 단추를 보여 준다 (시작 화면에서는 숨긴다)
  let maximized = false;
  let hover = null;       // 마우스가 올라가 있는 단추
  let pressed = null;     // 누르고 있는 단추
  let dragFrom = null;    // 손잡이를 누른 자리 (조금 움직이면 창을 옮기기 시작한다)
  let cursor = null;      // 크기 조절 커서
  let showTimer = 0;
  let tipTimer = 0;

  const linear = (v) => {
    const c = v / 255;
    return c <= 0.03928 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
  };
  const isDark = (rgb) =>
    0.2126 * linear((rgb >> 16) & 255) + 0.7152 * linear((rgb >> 8) & 255) +
    0.0722 * linear(rgb & 255) < 0.4;

  // 앱이 띄운 오류 화면에서는 창 단추를 늘 보여 준다
  const errorPage = () =>
    !!document.documentElement && document.documentElement.hasAttribute('data-gm-error');
  // 동영상 같은 것을 전체 화면으로 보는 동안에는 창 단추를 숨기고 맨 위도 페이지에 맡긴다
  const fullscreen = () => !!document.fullscreenElement;
  const visible = () => (shown || errorPage()) && !fullscreen();

  const showAfter = (ms) => {
    clearTimeout(showTimer);
    showTimer = setTimeout(() => {
      shown = true;
      paint();
    }, ms);
  };

  const onTheme = (color, height, spanList, isSplash) => {
    if (typeof color !== 'number' || typeof height !== 'number') return;
    const wasSplash = splash;
    dark = isDark(color);
    headerHeight = height;
    spans = Array.isArray(spanList) ? spanList.filter((x) => typeof x === 'number') : [];
    splash = isSplash === true;
    if (!pageReady || splash !== wasSplash) {
      if (splash) {
        shown = false;
        showAfter(SPLASH_LIMIT);
      } else if (!shown) {
        // 머리말이 화면에 실제로 그려질 때까지 잠깐 기다린다
        showAfter(600);
      }
    }
    pageReady = true;
    paint();
  };

  const setMaximized = (value) => {
    if (maximized === value) return;
    maximized = value;
    paint();
  };

  // ───────── 창 단추 그리기 ─────────
  const SVG = 'http://www.w3.org/2000/svg';
  // 30×30 가운데의 8×8 그림. 선이 흐려지지 않게 픽셀 가운데(.5)에 맞춘다.
  const GLYPH = {
    min: 'M11.5 15.5H19.5',
    max: 'M12.7 11.5H18.3A1.2 1.2 0 0 1 19.5 12.7V18.3A1.2 1.2 0 0 1 18.3 19.5H12.7' +
      'A1.2 1.2 0 0 1 11.5 18.3V12.7A1.2 1.2 0 0 1 12.7 11.5Z',
    // 뒤에 겹친 창은 위쪽과 오른쪽 변만 보인다
    restore: 'M12.7 13.5H16.3A1.2 1.2 0 0 1 17.5 14.7V18.3A1.2 1.2 0 0 1 16.3 19.5H12.7' +
      'A1.2 1.2 0 0 1 11.5 18.3V14.7A1.2 1.2 0 0 1 12.7 13.5Z' +
      'M14 11.5H18.3A1.2 1.2 0 0 1 19.5 12.7V17',
    close: 'M11.5 11.5L19.5 19.5M19.5 11.5L11.5 19.5',
  };
  const TIP = { min: '최소화', max: '최대화', restore: '이전 크기로', close: '닫기' };

  const css = (el, styles) => {
    for (const key in styles) el.style.setProperty(key, styles[key], 'important');
  };

  let host = null;
  let tip = null;
  const icons = {};

  const build = () => {
    if (host || !document.documentElement) return;
    host = document.createElement('div');
    host.setAttribute('aria-hidden', 'true');
    css(host, {
      all: 'initial', position: 'fixed', top: '0', right: '0', left: 'auto', bottom: 'auto',
      margin: '0', padding: '0', border: '0', background: 'transparent', overflow: 'visible',
      width: `${BUTTON * NAMES.length}px`, height: `${BUTTON}px`,
      'z-index': '2147483647', 'pointer-events': 'none', opacity: '0',
      transition: 'opacity 220ms',
    });
    let root = host;
    try {
      root = host.attachShadow({ mode: 'closed' });
    } catch (e) {}
    const row = document.createElement('div');
    css(row, { display: 'flex', position: 'relative', width: '100%', height: '100%' });
    for (const name of NAMES) {
      const svg = document.createElementNS(SVG, 'svg');
      svg.setAttribute('width', BUTTON);
      svg.setAttribute('height', BUTTON);
      svg.setAttribute('viewBox', `0 0 ${BUTTON} ${BUTTON}`);
      css(svg, { display: 'block', flex: 'none', overflow: 'visible' });
      const path = document.createElementNS(SVG, 'path');
      path.setAttribute('fill', 'none');
      path.setAttribute('stroke-width', '1');
      path.setAttribute('stroke-linecap', 'round');
      path.setAttribute('stroke-linejoin', 'round');
      if (name === 'min') path.setAttribute('shape-rendering', 'crispEdges');
      svg.appendChild(path);
      row.appendChild(svg);
      icons[name] = { svg, path };
    }
    tip = document.createElement('div');
    css(tip, {
      position: 'absolute', top: `${BUTTON + 6}px`, right: '4px', padding: '4px 8px',
      'border-radius': '4px', font: '12px/16px "Segoe UI", "Malgun Gothic", sans-serif',
      'white-space': 'nowrap', opacity: '0', transition: 'opacity 120ms',
    });
    row.appendChild(tip);
    root.appendChild(row);
    document.documentElement.appendChild(host);
    // 사진 뷰어 같은 대화상자는 브라우저의 맨 위 층(top layer)에 그려져 z-index 와 상관없이
    // 창 단추를 덮는다. 창 단추도 그 층에 올린다.
    if (typeof host.showPopover === 'function') host.setAttribute('popover', 'manual');
  };

  // 창 단추를 맨 위 층의 가장 위로 올린다 (나중에 연 것이 위에 온다)
  const raise = () => {
    if (!host || !host.isConnected || typeof host.showPopover !== 'function') return;
    try {
      if (host.matches(':popover-open')) host.hidePopover();
      host.showPopover();
    } catch (e) {}
  };

  // 다른 것이 맨 위 층에 올라오면(대화상자·팝오버가 열리면) 창 단추를 다시 그 위로 올린다.
  // 지난번에 올렸을 때 열려 있지 않던 것이 열려 있으면 그것이 창 단추 위에 있다.
  let below = new Set();
  const checkTopLayer = () => {
    // 팝오버를 모르는 오래된 런타임에서는 할 일이 없다 (':popover-open' 도 쓸 수 없다)
    if (!host || typeof host.showPopover !== 'function' || fullscreen()) return;
    let open = [];
    let ours = false;
    try {
      open = [...document.querySelectorAll(':popover-open, dialog:modal')].filter((el) => el !== host);
      ours = host.isConnected && host.matches(':popover-open');
    } catch (e) {}
    const fresh = open.some((el) => !below.has(el));
    below = new Set(open);
    if (!ours || fresh) raise();
  };
  document.addEventListener('toggle', (e) => {
    if (e.target !== host) setTimeout(checkTopLayer, 0);
  }, true);
  document.addEventListener('fullscreenchange', () => {
    leave();
    paint();
  });

  const paint = () => {
    build();
    if (!host) return;
    if (!host.isConnected && document.documentElement) {
      document.documentElement.appendChild(host);
    }
    checkTopLayer();
    const on = visible();
    const rest = dark ? 'rgba(227,227,227,0.78)' : 'rgba(31,31,31,0.78)';
    for (const name of NAMES) {
      const { svg, path } = icons[name];
      const lit = on && hover === name;
      // 빛의 색: 닫기는 붉은빛, 나머지는 Google 메시지의 강조색(푸른빛)
      const glow = name === 'close'
        ? (dark ? '255,138,128' : '229,57,53')
        : (dark ? '168,199,250' : '26,115,232');
      const strength = pressed === name ? 0.6 : 1;
      // 서서히 켜지고(160ms) 더 천천히 꺼진다(360ms)
      const ms = lit ? 160 : 360;
      path.setAttribute('d', GLYPH[name === 'max' && maximized ? 'restore' : name]);
      css(path, {
        transition: `stroke ${ms}ms ease-out`,
        stroke: lit ? `rgb(${glow})` : rest,
      });
      // 아이콘 둘레로 번지는 빛: 좁고 진한 빛 위에 넓고 옅은 빛을 겹친다
      css(svg, {
        transition: `filter ${ms}ms ease-out`,
        filter: lit
          ? `drop-shadow(0 0 1.6px rgba(${glow},${0.6 * strength})) ` +
            `drop-shadow(0 0 4px rgba(${glow},${0.38 * strength}))`
          : `drop-shadow(0 0 0 rgba(${glow},0)) drop-shadow(0 0 0 rgba(${glow},0))`,
      });
    }
    css(tip, {
      background: dark ? '#e3e3e3' : '#3c4043',
      color: dark ? '#1f1f1f' : '#ffffff',
    });
    css(host, { opacity: on ? '1' : '0' });
  };

  const hideTip = () => {
    clearTimeout(tipTimer);
    if (tip) css(tip, { opacity: '0' });
  };

  const showTipSoon = (name) => {
    hideTip();
    tipTimer = setTimeout(() => {
      if (!tip || hover !== name || pressed) return;
      tip.textContent = TIP[name === 'max' && maximized ? 'restore' : name];
      css(tip, { opacity: '1' });
    }, 700);
  };

  // ───────── 마우스 ─────────
  const isButton = (zone) => zone === 'min' || zone === 'max' || zone === 'close';
  const isEdge = (zone) => zone === 'n' || zone === 'nw' || zone === 'ne';

  const dragHeight = () =>
    headerHeight > 0 ? Math.min(72, Math.max(32, headerHeight)) : STRIP;

  // 창 단추가 놓이는 너비: 문서에 세로 스크롤 막대가 있으면 그 너비를 뺀 화면 너비
  // (position:fixed 인 창 단추는 스크롤 막대 왼쪽에 붙는다)
  const viewWidth = () =>
    (document.documentElement && document.documentElement.clientWidth) || window.innerWidth;

  const inDragSpan = (x) => {
    // 페이지가 아직 머리말을 알려 주지 않았으면 맨 위 띠 전체가 손잡이다
    if (!pageReady) return x < viewWidth() - BUTTON * NAMES.length;
    for (let i = 0; i + 1 < spans.length; i += 2) {
      if (x >= spans[i] && x < spans[i + 1]) return true;
    }
    return false;
  };

  // (x, y) 가 무엇을 하는 자리인지: 크기 조절 가장자리, 창 단추, 손잡이, 또는 페이지(null)
  const zoneAt = (x, y) => {
    const full = window.innerWidth;
    if (x < 0 || y < 0 || x >= full || fullscreen()) return null;
    if (!maximized && y < EDGE) {
      return x < CORNER ? 'nw' : x >= full - CORNER ? 'ne' : 'n';
    }
    // 스크롤 막대 위는 페이지에 맡긴다
    const width = viewWidth();
    if (x >= width) return null;
    if (visible() && y < BUTTON && x >= width - BUTTON * NAMES.length) {
      return NAMES[Math.floor((x - (width - BUTTON * NAMES.length)) / BUTTON)];
    }
    if (y < dragHeight() && inDragSpan(x)) return 'drag';
    return null;
  };

  // 가장자리에서는 그 아래 요소가 정한 커서 대신 크기 조절 커서를 보인다
  const CURSOR = { n: 'ns', nw: 'nwse', ne: 'nesw' };
  try {
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(Object.values(CURSOR).map((c) =>
      `html.gm-resize-${c},html.gm-resize-${c} *{cursor:${c}-resize!important}`).join(''));
    document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
  } catch (e) {}

  const setCursor = (value) => {
    if (cursor === value || !document.documentElement) return;
    const classes = document.documentElement.classList;
    if (cursor) classes.remove(`gm-resize-${cursor}`);
    if (value) classes.add(`gm-resize-${value}`);
    cursor = value;
  };

  const setHover = (zone) => {
    setCursor(CURSOR[zone] || null);
    const button = isButton(zone) ? zone : null;
    if (button === hover) return;
    hover = button;
    if (!button) pressed = null;
    if (button) showTipSoon(button);
    else hideTip();
    paint();
  };

  const leave = () => {
    dragFrom = null;
    setHover(null);
  };

  window.addEventListener('mousemove', (e) => {
    setHover(zoneAt(e.clientX, e.clientY));
    if (!dragFrom) return;
    if (!(e.buttons & 1)) {
      dragFrom = null;
    } else if (Math.abs(e.clientX - dragFrom.x) > 3 || Math.abs(e.clientY - dragFrom.y) > 3) {
      dragFrom = null;
      call('gmHost', 'drag');
    }
  }, true);
  document.addEventListener('mouseleave', leave);
  window.addEventListener('blur', leave);

  // 우리 자리에서 일어난 마우스 이벤트는 페이지가 받지 않게 한다
  const claim = (e) => {
    // 스크립트가 만든 클릭(el.click())과 키보드(Enter·Space)로 누른 클릭은 마우스가 아니다.
    // 좌표가 (0, 0) 이라 맨 왼쪽 위 크기 조절 자리로 잘못 판단해 막아 버리면 안 된다.
    if (!e.isTrusted || (e.type === 'click' && e.detail === 0)) return null;
    // 키보드(메뉴 키, Shift+F10)로 연 우클릭 메뉴도 마우스가 아니다 (button 이 -1 이다)
    if (e.button < 0 || (e.type === 'contextmenu' && e.button !== 2)) return null;
    // 페이지에서 누르고 우리 자리에서 뗀 것은 페이지가 받아야 누름 상태가 풀린다
    if ((e.type === 'mouseup' || e.type === 'pointerup') && !downClaimed) return null;
    const zone = zoneAt(e.clientX, e.clientY);
    if (!zone) return null;
    // 손잡이에서 왼쪽 단추가 아닌 것(우클릭 메뉴 등)은 페이지로 보낸다
    if (zone === 'drag' && e.button !== 0) return null;
    e.stopImmediatePropagation();
    // (pointerdown 을 preventDefault 하면 mousedown 이 오지 않는다)
    if (!e.type.startsWith('pointer')) e.preventDefault();
    return zone;
  };

  // 마지막으로 누른 것을 우리가 가져갔는지 (뗄 때도 같은 쪽이 받는다)
  let downClaimed = false;
  window.addEventListener('pointerdown', (e) => { downClaimed = claim(e) !== null; }, true);
  window.addEventListener('pointerup', claim, true);

  window.addEventListener('mousedown', (e) => {
    const zone = claim(e);
    downClaimed = zone !== null;
    if (!zone || e.button !== 0) return;
    if (isEdge(zone)) {
      call('gmHost', 'resize', zone);
    } else if (zone === 'drag') {
      dragFrom = { x: e.clientX, y: e.clientY };
    } else {
      pressed = zone;
      hideTip();
      paint();
    }
  }, true);

  window.addEventListener('mouseup', (e) => {
    const zone = claim(e);
    downClaimed = false;
    dragFrom = null;
    const was = pressed;
    pressed = null;
    if (was) paint();
    if (!zone || e.button !== 0 || zone !== was) return;
    call('gmHost', zone === 'min' ? 'minimize' : zone === 'max' ? 'toggleMaximize' : 'close');
  }, true);

  // 손잡이를 두 번 누르면 최대화하거나 이전 크기로 되돌린다.
  // (단추를 뗀 뒤에 한다: 누르고 있는 동안에는 Windows 가 창 크기 바꾸기를 받아 주지 않는다)
  window.addEventListener('dblclick', (e) => {
    if (claim(e) === 'drag' && e.button === 0) call('gmHost', 'toggleMaximize');
  }, true);

  for (const type of ['click', 'auxclick', 'contextmenu']) {
    window.addEventListener(type, claim, true);
  }

  // ───────── 시작 ─────────
  showAfter(SPLASH_LIMIT);
  call('gmHost', 'state').then((state) => {
    if (state) setMaximized(state.maximized === true);
  });
  if (document.documentElement) paint();
  document.addEventListener('DOMContentLoaded', paint);
  // (열고 닫을 때 신호가 없는 것도 있으므로 가끔 확인한다)
  setInterval(checkTopLayer, 1000);
})();
