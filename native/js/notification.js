// 웹페이지의 알림을 OS 알림으로 넘긴다.
// WebView 는 웹 알림을 직접 띄우지 못하므로 Notification API 를 앱 쪽으로 연결한다.
(() => {
  if (window.__gmWebBridge) return;
  window.__gmWebBridge = true;
  // 알림마다 번호를 붙여 두었다가, 눌린 알림의 번호로 그 알림을 찾는다 (최근 50개만 기억)
  // (문서마다 다른 번호에서 시작한다: 페이지를 다시 불러온 뒤 예전 알림을 눌러도 엉뚱한 대화가 열리지 않게.
  //  앱은 1 ~ 10억 사이의 번호만 받는다)
  let nextKey = Math.floor(Math.random() * 5e8);
  const recent = new Map();
  const send = (title, opts, notification) => {
    let key = 0;
    if (notification) {
      if (++nextKey >= 1e9) nextKey = 1;
      key = nextKey;
      recent.set(key, notification);
      if (recent.size > 50) recent.delete(recent.keys().next().value);
    }
    try {
      window.flutter_inappwebview.callHandler(
        'gmNotify', String(title || ''), String((opts && opts.body) || ''), key);
    } catch (e) {}
  };
  class GMNotification extends EventTarget {
    constructor(title, opts) {
      super();
      this.title = title;
      this.body = (opts && opts.body) || '';
      this.tag = (opts && opts.tag) || '';
      this.data = opts && opts.data;
      this.onclick = null;
      this.onclose = null;
      this.onerror = null;
      this.onshow = null;
      // onclick 도 진짜 알림처럼 event.target 이 이 알림인 채로 불리게 한다
      this.addEventListener('click', (e) => {
        if (typeof this.onclick === 'function') this.onclick.call(this, e);
      });
      send(title, opts, this);
    }
    close() {}
    static get permission() { return 'granted'; }
    static requestPermission(cb) {
      if (typeof cb === 'function') cb('granted');
      return Promise.resolve('granted');
    }
  }
  window.Notification = GMNotification;
  if (window.ServiceWorkerRegistration) {
    ServiceWorkerRegistration.prototype.showNotification = function (title, opts) {
      send(title, opts);
      return Promise.resolve();
    };
  }
  if (navigator.permissions && navigator.permissions.query) {
    const query = navigator.permissions.query.bind(navigator.permissions);
    navigator.permissions.query = (d) =>
      d && d.name === 'notifications'
        ? Promise.resolve({
            state: 'granted', onchange: null,
            addEventListener() {}, removeEventListener() {},
          })
        : query(d);
  }
  // 알림을 클릭했을 때 앱이 호출: 웹페이지가 해당 대화를 열게 한다
  window.__gmNotificationClicked = (key) => {
    const n = recent.get(key);
    if (!n) return;
    n.dispatchEvent(new Event('click'));
  };
})();
