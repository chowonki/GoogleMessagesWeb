// 창 단추(최소화·최대화·닫기)를 페이지 머리말 위에 얹기 위한 연결.
// 앱에 알려 주는 것:
// - 창 단추 자리의 배경색 (Google 메시지의 밝게/어둡게 설정은 Windows 설정과 따로 바뀌므로
//   화면에서 직접 읽는다)
// - 머리말의 높이
// - 시작 화면(스플래시)인지: Google 메시지가 아직 머리말을 그리기 전. 그동안 앱은 창 단추를 숨긴다
// - 머리말에서 아무것도 없는 가로 구간: 앱이 그 자리를 끌어 창을 옮기는 손잡이로 쓴다
// 그리고 머리말 오른쪽 끝을 창 단추 너비만큼 비운다.
// 창 단추를 앱이 직접 그리는 경우(Windows)에만 앱이 __gmCaptionWidth 를 넣어 준다.
(() => {
  if (window.top !== window || window.__gmTheme) return;
  window.__gmTheme = true;

  const captionWidth = window.__gmCaptionWidth || 0;
  // 머리말을 찾지 못한 화면(로그인 등)에서 손잡이로 쓰는 맨 위 띠의 높이
  const STRIP_HEIGHT = 40;
  // 이보다 좁은 빈 구간은 손잡이로 쓰지 않는다
  const MIN_GAP = 24;

  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 1;
  const ctx = canvas.getContext('2d', { willReadFrequently: true });

  // CSS 색 문자열(rgb, oklch, color() …) → [r, g, b, a]
  const rgba = (css) => {
    ctx.clearRect(0, 0, 1, 1);
    ctx.fillStyle = '#000';
    ctx.fillStyle = css;
    ctx.fillRect(0, 0, 1, 1);
    return ctx.getImageData(0, 0, 1, 1).data;
  };

  // (x, y) 에 보이는 배경색: 그 자리에 겹친 요소들을 위에서부터 보며 불투명한 배경을 찾고,
  // 그 위에 겹친 반투명한 배경(사진 뷰어의 어두운 막 등)을 섞는다.
  // [guessed]: 모달 대화상자에 가려 그 아래 바탕을 짐작했다 (실제 색과 다를 수 있다)
  let guessed = false;
  const backgroundAt = (x, y) => {
    guessed = false;
    const layers = [];
    const seen = new Set();
    // 배경을 하나 더 본다. 불투명하면 true (더 아래는 보이지 않는다)
    const add = (el) => {
      if (seen.has(el)) return false;
      seen.add(el);
      const c = rgba(getComputedStyle(el).backgroundColor);
      if (c[3] === 0) return false;
      layers.push(c);
      return c[3] >= 230;
    };
    const stack = document.elementsFromPoint(x, y);
    let opaque = stack.some(add);
    // 모달 대화상자가 열려 있으면 그 밖의 요소(본문)는 이 목록에서 빠진다: 대화상자의 막과
    // 맨 위 요소의 조상을 따라 그 아래 바탕을 마저 찾는다
    if (opaque) return blend(layers);
    let modal = null;
    try {
      modal = [...document.querySelectorAll('dialog:modal')].pop() || null;
    } catch (e) {}
    if (!modal) return null;
    // 대화상자 뒤를 어둡게 덮는 막(::backdrop)도 그 아래에 겹쳐 있다
    try {
      const c = rgba(getComputedStyle(modal, '::backdrop').backgroundColor);
      if (c[3] > 0) {
        layers.push(c);
        opaque = c[3] >= 230;
      }
    } catch (e) {}
    for (let el = stack.length ? stack[0].parentElement : null; el && !opaque; el = el.parentElement) {
      opaque = add(el);
    }
    if (!opaque && document.body) opaque = add(document.body);
    guessed = opaque;
    return blend(layers);
  };

  // 위에서부터 쌓인 배경색들을 섞은 색. 맨 아래가 불투명하지 않으면 null.
  const blend = (layers) => {
    const base = layers.pop();
    if (!base || base[3] < 230) return null;
    let [r, g, b] = base;
    for (let i = layers.length - 1; i >= 0; i--) {
      const a = layers[i][3] / 255;
      r = layers[i][0] * a + r * (1 - a);
      g = layers[i][1] * a + g * (1 - a);
      b = layers[i][2] * a + b * (1 - a);
    }
    return (Math.round(r) << 16) | (Math.round(g) << 8) | Math.round(b);
  };

  // 화면 너비: 문서에 세로 스크롤 막대가 있으면 그 너비를 뺀다. 창 단추(position:fixed)는
  // 스크롤 막대 왼쪽에 붙는다.
  const viewWidth = () => document.documentElement.clientWidth || window.innerWidth;

  // 화면 맨 위를 가로로 꽉 채운 머리말. Google 메시지의 머리말이 없으면 모양으로 찾는다.
  const findHeader = () => {
    const known = document.querySelector('mw-branded-header');
    if (known && known.getBoundingClientRect().height > 0) return known;
    const width = viewWidth();
    for (let el = document.elementFromPoint(width / 2, 3); el; el = el.parentElement) {
      const r = el.getBoundingClientRect();
      if (r.top <= 1 && r.width >= width - 2 && r.height >= 40 && r.height <= 80) {
        return el;
      }
    }
    return null;
  };

  const INTERACTIVE = 'a, button, input, textarea, select, label, [role="button"], ' +
    '[role="link"], [role="menuitem"], [role="tab"], [contenteditable=""], ' +
    '[contenteditable="true"], [tabindex]:not([tabindex="-1"])';

  // 머리말이 없을 때(사진 뷰어 등) 맨 위 띠에서 손잡이로 쓰지 않을 것: 누를 것, 사진·영상,
  // 사진 위에 겹친 글자 층(라이브 텍스트)
  const NOT_HANDLE = INTERACTIVE + ', img, video, canvas, .gm-ocr-layer, .gm-zoom-bar';

  // 머리말 위에 무언가 그려져 덮고 있는지: 그 자리에 겹친 것 중 머리말보다 위에 있는 것에
  // 색(배경)이나 그림이 있으면 덮인 것이다. 메뉴를 열면 화면 전체에 깔리는 투명한 막은
  // 덮은 것으로 보지 않는다.
  const coveredAt = (header, x, y) => {
    for (const el of document.elementsFromPoint(x, y)) {
      if (header.contains(el)) return false;
      if (el.contains(header)) {
        // 머리말을 지나치고 그 조상에 왔다: 모달 대화상자가 열려 있으면 그 밖의 것(머리말)은
        // 누를 수 없게 되어 이 목록에서 빠진다. 대화상자 아래에 깔린 것이다.
        try {
          return !!document.querySelector('dialog:modal');
        } catch (e) {
          return false;
        }
      }
      if (el.matches('img, video, canvas, svg')) return true;
      if (rgba(getComputedStyle(el).backgroundColor)[3] > 0) return true;
    }
    return false;
  };

  // 누르면 그 위의 것이 닫히는 막: 메뉴가 깐 투명한 막, 사진 뷰어 위에 뜬 대화상자의 어두운 막.
  // 사진 뷰어 자신의 막은 아니다 (사진 뷰어 위의 빈 곳은 창을 끄는 손잡이다).
  const VIEWER = 'mws-lightbox';
  const closingBackdrop = (el) => {
    const backdrop = el.closest('.cdk-overlay-backdrop');
    if (!backdrop) return false;
    if (rgba(getComputedStyle(backdrop).backgroundColor)[3] === 0) return true;
    // 막 다음(같은 덩어리 안)에 오는 내용이 사진 뷰어인지 본다. 다음 막이 나오면 거기까지다.
    for (let next = backdrop.nextElementSibling; next; next = next.nextElementSibling) {
      if (next.classList.contains('cdk-overlay-backdrop')) break;
      if (next.matches(VIEWER) || next.querySelector(VIEWER)) return false;
    }
    return true;
  };

  // 창 단추 자리에 걸친, 덮개(사진 뷰어) 안의 단추들이 창 단추 왼쪽으로 비켜나도록 그 단추들이 든
  // 가로 줄의 오른쪽에 창 단추만큼 여백을 준다
  const CAPTION_HEIGHT = 30;
  const makeRoom = (hidden) => {
    const width = viewWidth();
    const left = width - captionWidth;
    for (const el of document.querySelectorAll(INTERACTIVE)) {
      if (hidden.contains(el) || el.closest('.gm-caption-room')) continue;
      const r = el.getBoundingClientRect();
      if (!(r.width > 0 && r.height > 0 && r.top < CAPTION_HEIGHT && r.bottom > 0 &&
            r.right > left && r.left < width)) continue;
      for (let row = el.parentElement; row && row !== document.body; row = row.parentElement) {
        const rr = row.getBoundingClientRect();
        if (rr.top > CAPTION_HEIGHT) break;
        if (rr.width >= width / 2 && rr.right > width - 2) {
          row.classList.add('gm-caption-room');
          break;
        }
      }
    }
  };

  // 머리말(없으면 맨 위 띠)에서 누를 것이 없는 가로 구간들: [왼쪽, 오른쪽, 왼쪽, 오른쪽, …]
  // [hidden]: 덮여서 보이지 않는 머리말. 그 안의 것은 보지 않는다.
  const emptySpans = (header, bottom, hidden) => {
    const limit = viewWidth() - captionWidth;
    const taken = [];
    for (const el of (header || document).querySelectorAll(header ? INTERACTIVE : NOT_HANDLE)) {
      if (hidden && hidden.contains(el)) continue;
      const r = el.getBoundingClientRect();
      if (r.width > 0 && r.height > 0 && r.bottom > 0 && r.top < bottom &&
          r.right > 0 && r.left < limit) {
        taken.push([r.left - 4, r.right + 4]);
      }
    }
    taken.sort((a, b) => a[0] - b[0]);
    taken.push([limit, limit]);
    const spans = [];
    let from = 0;
    for (const [left, right] of taken) {
      if (left - from >= MIN_GAP) {
        // 메뉴·대화상자 같은 것이 그 자리를 덮고 있으면 손잡이로 쓰지 않는다. 머리말이 없을 때도
        // 누르면 메뉴·대화상자가 닫히는 막 위는 비워 둔다.
        const top = document.elementFromPoint((from + left) / 2, bottom / 2);
        const free = header ? header.contains(top) :
          top && !top.closest(NOT_HANDLE) && !closingBackdrop(top);
        if (free) spans.push(Math.round(from), Math.round(left));
      }
      from = Math.max(from, right);
    }
    return spans;
  };

  let sent = '';
  const report = () => {
    const width = viewWidth();
    if (document.hidden || !document.body || width < 40) return;
    // 창 단추가 놓이는 자리(오른쪽 위)의 색
    const color = backgroundAt(width - Math.max(captionWidth / 2, 8), 6);
    if (color === null) return;
    let header = findHeader();
    // 사진 뷰어처럼 화면 전체를 덮는 것이 머리말 위에 떠 있으면 머리말이 없는 화면처럼
    // 맨 위 띠의 빈 곳을 손잡이로 쓴다 (시작 화면은 아니다)
    let hidden = null;
    if (header) {
      const r = header.getBoundingClientRect();
      if (coveredAt(header, width / 2, Math.max(2, Math.min(r.height / 2, 20)))) {
        hidden = header;
        header = null;
        if (captionWidth) makeRoom(hidden);
      }
    }
    // (짐작한 색도 지금만 쓰고 저장하지 않게 덮인 것으로 알린다)
    const covered = !!hidden || guessed;
    const height = header ? Math.round(header.getBoundingClientRect().height) : 0;
    const spans = captionWidth ? emptySpans(header, height || STRIP_HEIGHT, hidden) : [];
    // 처음의 빈 문서도 시작 화면이다. 로그인 같은 다른 사이트의 화면에는 머리말이 원래 없으므로
    // 시작 화면으로 보지 않는다
    const splash = !header && !covered &&
      (location.hostname === 'messages.google.com' || location.protocol === 'about:');
    const key = [color, height, splash, covered, ...spans].join();
    if (key === sent) return;
    try {
      // covered: 머리말이 덮여 있다. 이때의 색(어두운 막)은 앱이 다음 시작 때 쓰도록 저장하지 않는다.
      window.flutter_inappwebview.callHandler('gmTheme', color, height, spans, splash, covered);
      sent = key;
    } catch (e) {
      // 앱과의 연결이 아직 준비되지 않음: 다음 기회에 다시 보낸다
    }
  };

  let queued = false;
  const schedule = () => {
    if (queued) return;
    queued = true;
    requestAnimationFrame(() => {
      queued = false;
      report();
    });
  };

  const start = () => {
    if (captionWidth) {
      const style = document.createElement('style');
      style.textContent =
        `mw-branded-header .container { padding-right: ${captionWidth}px !important; ` +
        'box-sizing: border-box !important; } ' +
        `.gm-caption-room { padding-right: ${captionWidth}px !important; ` +
        'box-sizing: border-box !important; }';
      document.head.appendChild(style);
    }
    const options = { attributes: true, attributeFilter: ['class', 'style'] };
    const observer = new MutationObserver(schedule);
    observer.observe(document.documentElement, options);
    observer.observe(document.body, options);
    schedule();
  };

  // 누른 뒤에는 메뉴가 열리거나 화면이 바뀌기 쉽다: 곧바로, 그리고 움직임이 끝난 뒤 다시 본다
  window.addEventListener('click', () => {
    schedule();
    setTimeout(report, 350);
  }, true);
  window.addEventListener('flutterInAppWebViewPlatformReady', schedule);
  window.addEventListener('load', schedule);
  window.addEventListener('resize', schedule);
  document.addEventListener('visibilitychange', schedule);
  window.matchMedia('(prefers-color-scheme: dark)')
    .addEventListener('change', schedule);
  if (document.body) start();
  else document.addEventListener('DOMContentLoaded', start);
  // 화면 전환(로그인 → 대화 목록, 설정 열기 등)은 위 신호로 다 잡히지 않는다.
  // (창이 숨겨져 있을 때는 report 가 바로 끝나고, 다시 보이면 visibilitychange 로 읽는다)
  setInterval(report, 1000);
})();
