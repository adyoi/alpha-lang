(function () {
  var root = document.documentElement;
  var btn = document.getElementById('theme-toggle');
  var menu = document.querySelector('.menu-btn');
  var scrim = document.getElementById('scrim');

  var SUN = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="12" cy="12" r="4.2"/><path d="M12 2v2.2M12 19.8V22M2 12h2.2M19.8 12H22M4.9 4.9l1.6 1.6M17.5 17.5l1.6 1.6M19.1 4.9l-1.6 1.6M6.5 17.5l-1.6 1.6"/></svg>';
  var MOON = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M21 14.5A8.5 8.5 0 1 1 9.5 3a6.5 6.5 0 0 0 11.5 11.5z"/></svg>';

  function current() { return root.getAttribute('data-theme') === 'light' ? 'light' : 'dark'; }
  function apply(t) {
    root.setAttribute('data-theme', t);
    var meta = document.querySelector('meta[name="theme-color"]');
    if (meta) meta.setAttribute('content', t === 'dark' ? '#0b0b0b' : '#ffffff');
    try { localStorage.setItem('alpha-theme', t); } catch (e) {}
    if (btn) {
      btn.innerHTML = (t === 'dark' ? SUN : MOON);
      btn.setAttribute('aria-label', t === 'dark' ? 'Switch to light theme' : 'Switch to dark theme');
      btn.setAttribute('title', t === 'dark' ? 'Switch to light theme' : 'Switch to dark theme');
    }
  }
  if (btn) {
    btn.addEventListener('click', function () { apply(current() === 'dark' ? 'light' : 'dark'); });
    apply(current());
  }

  function navOpen() { return document.body.classList.contains('nav-open'); }
  function setNav(open) {
    document.body.classList.toggle('nav-open', open);
    if (menu) {
      menu.setAttribute('aria-expanded', open ? 'true' : 'false');
      menu.setAttribute('aria-label', open ? 'Close navigation' : 'Open navigation');
    }
  }
  if (menu) menu.addEventListener('click', function () { setNav(!navOpen()); });
  if (scrim) scrim.addEventListener('click', function () { setNav(false); });
  document.addEventListener('keydown', function (e) {
    if (e.key === 'Escape' && navOpen()) { setNav(false); if (menu) menu.focus(); }
  });

  var navLinks = Array.prototype.slice.call(document.querySelectorAll('a.nav-link'));
  navLinks.forEach(function (a) {
    a.addEventListener('click', function () { if (navOpen()) setNav(false); });
  });

  var box = document.getElementById('search-box');
  var results = document.getElementById('search-results');
  function doSearch() {
    var q = (box && box.value ? box.value : '').trim().toLowerCase();
    var groups = document.querySelectorAll('.nav-group');
    navLinks.forEach(function (a) {
      var show = !q || a.textContent.toLowerCase().indexOf(q) !== -1;
      a.style.display = show ? '' : 'none';
    });
    for (var g = 0; g < groups.length; g++) {
      var links = groups[g].querySelectorAll('a.nav-link');
      var vis = false;
      for (var i = 0; i < links.length; i++) { if (links[i].style.display !== 'none') { vis = true; break; } }
      groups[g].style.display = (!q || vis) ? '' : 'none';
    }
    if (!results) return;
    results.innerHTML = '';
    if (!q || q.length < 2 || !window.ALPHA_SEARCH) return;
    var n = 0;
    for (var pi = 0; pi < window.ALPHA_SEARCH.length && n < 24; pi++) {
      var pg = window.ALPHA_SEARCH[pi];
      if (pg.t.toLowerCase().indexOf(q) !== -1) {
        var a0 = document.createElement('a');
        a0.href = pg.u; a0.textContent = pg.t; a0.className = 'search-hit';
        results.appendChild(a0); n++;
        continue;
      }
      for (var hi = 0; hi < pg.h.length && n < 24; hi++) {
        if (pg.h[hi][1].toLowerCase().indexOf(q) !== -1) {
          var a1 = document.createElement('a');
          a1.href = pg.u + '#' + pg.h[hi][0];
          a1.textContent = pg.t + ' \u203a ' + pg.h[hi][1];
          a1.className = 'search-hit';
          results.appendChild(a1); n++;
        }
      }
    }
    if (n === 0) {
      var d = document.createElement('div');
      d.textContent = 'No matches found';
      d.className = 'search-hit none';
      results.appendChild(d);
    }
  }
  if (box) {
    box.addEventListener('input', doSearch);
    box.addEventListener('keydown', function (e) {
      if (e.key === 'Escape') { box.value = ''; doSearch(); box.blur(); }
    });
  }

  var tocLinks = Array.prototype.slice.call(document.querySelectorAll('.toc a'));
  if (tocLinks.length && 'IntersectionObserver' in window) {
    var map = {};
    tocLinks.forEach(function (a) {
      var href = a.getAttribute('href') || '';
      if (href.charAt(0) === '#') map[href.slice(1)] = a;
    });
    var obs = new IntersectionObserver(function (entries) {
      entries.forEach(function (en) {
        if (!en.isIntersecting) return;
        var a = map[en.target.id];
        if (!a) return;
        tocLinks.forEach(function (x) { x.classList.remove('active'); });
        a.classList.add('active');
      });
    }, { rootMargin: '0px 0px -70% 0px', threshold: 0 });
    Object.keys(map).forEach(function (id) {
      var el = document.getElementById(id);
      if (el) obs.observe(el);
    });
  }

  function copyText(text) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      return navigator.clipboard.writeText(text);
    }
    var ta = document.createElement('textarea');
    ta.value = text; ta.style.position = 'fixed'; ta.style.left = '-9999px';
    document.body.appendChild(ta); ta.select();
    try { document.execCommand('copy'); } catch (e) {}
    document.body.removeChild(ta);
    return Promise.resolve();
  }
  Array.prototype.slice.call(document.querySelectorAll('.code-wrap')).forEach(function (wrap) {
    var code = wrap.querySelector('pre code');
    var btn = wrap.querySelector('.copy-btn');
    if (!code) return;
    if (!btn) {
      var bar = wrap.querySelector('.code-bar');
      if (!bar) {
        bar = document.createElement('div');
        bar.className = 'code-bar';
        var lang = document.createElement('span');
        lang.className = 'code-lang';
        lang.textContent = 'code';
        bar.appendChild(lang);
        btn = document.createElement('button');
        btn.type = 'button'; btn.className = 'copy-btn'; btn.textContent = 'Copy';
        btn.setAttribute('aria-label', 'Copy code');
        bar.appendChild(btn);
        wrap.insertBefore(bar, wrap.firstChild);
      }
    }
    if (!btn) return;
    btn.addEventListener('click', function () {
      copyText(code.textContent || '').then(function () {
        btn.textContent = 'Copied';
        btn.classList.add('copied');
        setTimeout(function () { btn.textContent = 'Copy'; btn.classList.remove('copied'); }, 1600);
      });
    });
  });

  try {
    var path = (location.pathname.split('/').pop() || 'index.html').toLowerCase();
    navLinks.forEach(function (a) {
      var href = (a.getAttribute('href') || '').toLowerCase();
      if (href === path) a.setAttribute('aria-current', 'page');
    });
  } catch (e) {}
})();