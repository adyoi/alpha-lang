(function () {
  var root = document.documentElement;
  var btn = document.getElementById('theme-toggle');
  var menu = document.querySelector('.menu-btn');
  var scrim = document.getElementById('scrim');

  function current() { return root.getAttribute('data-theme') === 'light' ? 'light' : 'dark'; }
  function apply(t) {
    root.setAttribute('data-theme', t);
    try { localStorage.setItem('alpha-theme', t); } catch (e) {}
    if (btn) {
      btn.innerHTML = '<span aria-hidden="true">' + (t === 'dark' ? '&#9728;' : '&#127769;') + '</span>';
      btn.setAttribute('aria-label', t === 'dark' ? 'Switch to light theme' : 'Switch to dark theme');
    }
  }
  if (btn) {
    btn.addEventListener('click', function () { apply(current() === 'dark' ? 'light' : 'dark'); });
    apply(current());
  }

  /* mobile drawer: toggled, Escape-closable, focus returns to trigger */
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

  /* search: filters the sidebar and matches page headings */
  var box = document.getElementById('search-box');
  var results = document.getElementById('search-results');
  var navLinks = Array.prototype.slice.call(document.querySelectorAll('a.nav-link'));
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
      d.textContent = 'No matches'; d.className = 'search-hit none';
      results.appendChild(d);
    }
  }
  if (box) {
    box.addEventListener('input', doSearch);
    box.addEventListener('keydown', function (e) { if (e.key === 'Escape') { box.value = ''; doSearch(); box.blur(); } });
  }

  /* scrollspy for the in-page TOC */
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
})();