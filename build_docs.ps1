#Requires -Version 5.1
<#
.SYNOPSIS
  GitBook-style static documentation generator for Alpha.

.DESCRIPTION
  Renders project markdown docs at repo root (README, LANGUAGE, BUILTINS,
  LIBRARIES, COMPILER_VM_ROADMAP, AUDIT, ASSUMPTIONS, CHANGELOG) plus
  handcrafted pages (Home, CLI Reference, Samples, Testing) into docs/.
  GitHub Pages serves docs/ directly, so index.html lands at the docs
  root, not a nested site/ folder.

  The output is a zero-dependency static site:
    * sidebar navigation (grouped lists) + per-page "On this page" TOC
    * client-side search over pages and headings (search.js)
    * dark/light theme toggle (persisted, honours prefers-color-scheme)
    * prev/next paging, mobile drawer, scrollspy, skip link

  Regenerate with:
    powershell -ExecutionPolicy Bypass -File build_docs.ps1

  Open docs/index.html. Generated files (docs/*.html, docs/assets/*)
  are committed so Pages serves them as-is.
#>
param()

$ErrorActionPreference = 'Stop'
# allow running from docs/ (original) OR from repo root (after move)
if ((Split-Path -Leaf $PSScriptRoot) -eq 'docs') {
  $root = Split-Path -Parent $PSScriptRoot
  $site = $PSScriptRoot
} else {
  $root = $PSScriptRoot
  $site = Join-Path $PSScriptRoot 'docs'
}

# version: single source of truth is src/version.h
$VERSION = '0.0.0'
$vh = Get-Content (Join-Path $root 'src\version.h') -Raw
if ($vh -match 'ALPHA_VERSION\s+"([^"]+)"') { $VERSION = $Matches[1] }

# dynamic counts (keeps docs in sync with the repo)
$VALIDCOUNT = @(Get-ChildItem (Join-Path $root 'tests\valid\*.alpha') -ErrorAction SilentlyContinue).Count
$INVALIDCOUNT = @(Get-ChildItem (Join-Path $root 'tests\invalid\*.alpha') -ErrorAction SilentlyContinue).Count
$VMCOUNT = @(Get-ChildItem (Join-Path $root 'tests\valid\*_vm.alpha') -ErrorAction SilentlyContinue).Count
$TESTCOUNT = $VALIDCOUNT + $INVALIDCOUNT
$RELEASECOUNT = 0
$chlog = Join-Path $root 'CHANGELOG.md'
if (Test-Path $chlog) {
  $RELEASECOUNT = @((Get-Content $chlog) | Where-Object { $_ -match '^## \[0\.1\.\d+\]' }).Count
}

# page table: slug, title, sidebar group, source markdown (or hand fragment)
$pages = @(
  @{ slug = 'index';           title = 'Home';              group = 'Home';     src = $null; hand = 'home' },
  @{ slug = 'getting-started'; title = 'Getting Started';   group = 'Start';    src = 'README.md'; hand = 'getting-started' },
  @{ slug = 'cli';             title = 'CLI Reference';     group = 'Start';    src = $null; hand = 'cli' },
  @{ slug = 'samples';         title = 'Samples';           group = 'Start';    src = $null; hand = 'samples' },
  @{ slug = 'language';        title = 'Language Reference'; group = 'Language'; src = 'LANGUAGE.md'; hand = $null },
  @{ slug = 'builtins';        title = 'Builtins';          group = 'Language'; src = 'BUILTINS.md'; hand = $null },
  @{ slug = 'libraries';       title = 'Libraries';         group = 'Language'; src = 'LIBRARIES.md'; extra = 'libs\README.md'; hand = $null },
  @{ slug = 'roadmap';         title = 'Roadmap';           group = 'Project';  src = 'COMPILER_VM_ROADMAP.md'; hand = $null },
  @{ slug = 'systems';         title = 'Systems Readiness'; group = 'Project';  src = 'SYSTEMS_READINESS.md'; hand = $null },
  @{ slug = 'pqc';             title = 'PQC Readiness';     group = 'Project';  src = 'PQC.md'; hand = $null },
  @{ slug = 'platform';        title = 'Web / Desktop / Mobile'; group = 'Project'; src = 'PLATFORM_READINESS.md'; hand = $null },
  @{ slug = 'testing';         title = 'Testing';           group = 'Project';  src = $null; hand = 'testing' },
  @{ slug = 'audit';           title = 'Audit';             group = 'Project';  src = 'AUDIT.md'; hand = $null },
  @{ slug = 'assumptions';     title = 'Assumptions';       group = 'Project';  src = 'ASSUMPTIONS.md'; hand = $null },
  @{ slug = 'changelog';       title = 'Changelog';         group = 'Project';  src = 'CHANGELOG.md'; hand = $null }
)

# markdown basename -> page html, so [text](FILE.md) links resolve on the site
$linkMap = @{}
foreach ($p in $pages) { if ($p.src) { $linkMap[(Split-Path $p.src -Leaf)] = "$($p.slug).html" } }

function Convert-Slug([string]$t) {
  $s = $t.ToLowerInvariant()
  $s = $s -replace '[^a-z0-9\s-]', ''
  $s = $s -replace '\s+', '-'
  $s = $s -replace '-{2,}', '-'
  $s = $s.Trim('-')
  if (-not $s) { $s = 'section' }
  return $s
}

function Convert-Inline([string]$s) {
  $s = $s.Replace('&', '&amp;').Replace('<', '&lt;').Replace('>', '&gt;')
  $parts = $s -split '`'
  $out = New-Object System.Text.StringBuilder
  for ($i = 0; $i -lt $parts.Count; $i++) {
    $p = $parts[$i]
    if ($i % 2 -eq 1) {
      [void]$out.Append('<code>').Append($p).Append('</code>')
    } else {
      $p = $p -replace '\*\*([^*]+)\*\*', '<strong>$1</strong>'
      $p = $p -replace '(?<!\*)\*([^*]+)\*(?!\*)', '<em>$1</em>'
      $p = [regex]::Replace($p, '\[([^\]]+)\]\(([^)\s]+)\)', {
        param($m)
        $txt = $m.Groups[1].Value
        $url = $m.Groups[2].Value
        if ($url -match '^(https?:|mailto:)') {
          return '<a href="' + $url + '" target="_blank" rel="noopener">' + $txt + '</a>'
        }
        $clean = $url
        $frag = ''
        $hash = $url.IndexOf('#')
        if ($hash -ge 0) { $clean = $url.Substring(0, $hash); $frag = $url.Substring($hash) }
        if ($clean -match '\.md$') {
          $base = Split-Path $clean -Leaf
          if ($script:LinkMap.ContainsKey($base)) { $clean = $script:LinkMap[$base] }
        }
        return '<a href="' + $clean + $frag + '">' + $txt + '</a>'
      })
      [void]$out.Append($p)
    }
  }
  return $out.ToString()
}

function Convert-Md([string]$mdText) {
  $script:LinkMap = $linkMap
  $script:ItemBuf = $null
  $lines = ($mdText -replace "`r`n", "`n") -split "`n"
  $html = New-Object System.Text.StringBuilder
  $toc = New-Object System.Collections.ArrayList
  $para = New-Object System.Collections.ArrayList
  $stack = New-Object System.Collections.ArrayList   # @{ depth; kind }
  $usedIds = @{}

  function Flush-Para {
    if ($para.Count -gt 0) {
      $joined = ($para.ToArray()) -join ' '
      [void]$html.Append('<p>').Append((Convert-Inline $joined)).Append("</p>`n")
      $para.Clear() | Out-Null
    }
  }
  function Close-ListsDown([int]$depth) {
    while ($stack.Count -gt 0 -and $stack[$stack.Count - 1].depth -ge $depth) {
      $top = $stack[$stack.Count - 1]
      $stack.RemoveAt($stack.Count - 1)
      if ($script:ItemBuf) { [void]$html.Append((Convert-Inline ($script:ItemBuf.ToArray() -join ' '))) }
      [void]$html.Append("</li></$($top.kind)>`n")
      $script:ItemBuf = $null
    }
  }
  function Close-All {
    Close-ListsDown 0
    while ($stack.Count -gt 0) {
      $top = $stack[$stack.Count - 1]
      $stack.RemoveAt($stack.Count - 1)
      [void]$html.Append("</$($top.kind)>`n")
    }
  }

  $i = 0
  while ($i -lt $lines.Count) {
    $line = $lines[$i]

    if ($line -match '^\s*```(.*)$') {
      Flush-Para
      Close-All
      $lang = $Matches[1].Trim()
      $i++
      $code = New-Object System.Text.StringBuilder
      while ($i -lt $lines.Count -and $lines[$i] -notmatch '^\s*```\s*$') {
        [void]$code.Append($lines[$i]).Append("`n")
        $i++
      }
      $i++
      $safeLang = ''
      $cls = ''
      if ($lang) { $safeLang = ($lang -replace '[^a-zA-Z0-9_-]', ''); $prismLang = $safeLang; if ($safeLang -eq 'alpha') { $prismLang = 'clike' }; if ($safeLang -eq 'text' -or $safeLang -eq 'txt') { $prismLang = 'plain' }; $cls = ' class="language-' + $prismLang + '" data-lang="' + $safeLang + '"' }
      $esc = $code.ToString().Replace('&', '&amp;').Replace('<', '&lt;').Replace('>', '&gt;')
      [void]$html.Append('<div class="code-wrap">')
      if ($lang) { [void]$html.Append('<div class="code-bar"><span class="code-lang">').Append($safeLang).Append('</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>') }
      [void]$html.Append('<pre class="code"><code').Append($cls).Append('>').Append($esc).Append("</code></pre></div>`n")
      continue
    }

    if ($line -match '^(#{1,6})\s+(.*)$') {
      Flush-Para
      Close-All
      $lvl = $Matches[1].Length
      $text = $Matches[2].Trim()
      $plain = ($text -replace '`', '' -replace '\*\*', '' -replace '\*', '').Trim()
      $id = Convert-Slug $plain
      if ($usedIds.ContainsKey($id)) { $usedIds[$id]++; $id = "$id-$($usedIds[$id])" } else { $usedIds[$id] = 0 }
      if ($lvl -ge 2 -and $lvl -le 3) { [void]$toc.Add(@{ id = $id; text = $plain; level = $lvl }) }
      [void]$html.Append("<h$lvl id=`"$id`">").Append((Convert-Inline $text)).Append("</h$lvl>`n")
      $i++
      continue
    }

    if ($line -match '^\s*(-{3,}|\*{3,})\s*$') {
      Flush-Para
      Close-All
      [void]$html.Append("<hr>`n")
      $i++
      continue
    }

    if ($line -match '^\s*\|') {
      Flush-Para
      Close-All
      $tbl = New-Object System.Collections.ArrayList
      while ($i -lt $lines.Count -and $lines[$i] -match '^\s*\|') { [void]$tbl.Add($lines[$i].Trim()); $i++ }
      [void]$html.Append("<table>`n")
      $headOpen = $false
      $bodyOpen = $false
      $seenSep = $false
      foreach ($tr in $tbl) {
        $isSep = ($tr -match '^\|?[\s|:-]+$') -and ($tr -match '-')
        if ($isSep -and -not $seenSep) {
          $seenSep = $true
          if ($headOpen) { [void]$html.Append("</tr>`n</thead>`n"); $headOpen = $false }
          [void]$html.Append("<tbody>`n")
          $bodyOpen = $true
          continue
        }
        $cells = [regex]::Split($tr.Trim('|'), '(?<!\\)\|') | ForEach-Object { $_.Trim().Replace('\|', '|') }
        if (-not $bodyOpen) {
          $headOpen = $true
          [void]$html.Append("<thead>`n<tr>")
        } else {
          [void]$html.Append('<tr>')
        }
        $tag = 'td'
        if (-not $bodyOpen) { $tag = 'th' }
        foreach ($c in $cells) { [void]$html.Append('<' + $tag + '>').Append((Convert-Inline $c)).Append('</' + $tag + '>') }
        [void]$html.Append("</tr>`n")
      }
      if ($headOpen) { [void]$html.Append("</tr>`n</thead>`n") }
      if ($bodyOpen) { [void]$html.Append("</tbody>`n") }
      [void]$html.Append("</table>`n")
      continue
    }

    if ($line -match '^\s*>') {
      Flush-Para
      Close-All
      $q = New-Object System.Collections.ArrayList
      while ($i -lt $lines.Count -and $lines[$i] -match '^\s*>(.*)$') { [void]$q.Add($Matches[1]); $i++ }
      [void]$html.Append('<blockquote><p>').Append((Convert-Inline (($q.ToArray()) -join ' '))).Append("</p></blockquote>`n")
      continue
    }

    if ($line -match '^(\s*)([-*]|\d+\.)\s+(.*)$') {
      Flush-Para
      $indent = $Matches[1].Length
      $marker = $Matches[2]
      $content = $Matches[3]
      $depth = [Math]::Floor($indent / 2)
      if ($depth -gt 3) { $depth = 3 }
      $kind = 'ul'
      if ($marker -match '\d') { $kind = 'ol' }
      Close-ListsDown ($depth + 1)
      if ($stack.Count -gt 0 -and $stack[$stack.Count - 1].depth -eq $depth) {
        if ($script:ItemBuf) { [void]$html.Append((Convert-Inline ($script:ItemBuf.ToArray() -join ' '))) }
        [void]$html.Append("</li>`n")
        $script:ItemBuf = $null
      }
      if ($stack.Count -eq 0 -or $stack[$stack.Count - 1].depth -lt $depth) {
        [void]$html.Append("<$kind>`n")
        [void]$stack.Add(@{ depth = $depth; kind = $kind })
      }
      [void]$html.Append('<li>')
      $script:ItemBuf = New-Object System.Collections.ArrayList
      [void]$script:ItemBuf.Add($content)
      $i++
      continue
    }

    if ($script:ItemBuf -and $line -match '^\s+\S' -and $line -notmatch '^\s*(#{1,6}\s|```|\||>)') {
      [void]$script:ItemBuf.Add($line.Trim())
      $i++
      continue
    }

    if ($line -match '^\s*$') {
      Flush-Para
      if ($script:ItemBuf -or $stack.Count -gt 0) {
        $nextIsItem = $false
        $j = $i + 1
        while ($j -lt $lines.Count -and $lines[$j] -match '^\s*$') { $j++ }
        if ($j -lt $lines.Count -and $lines[$j] -match '^(\s*)([-*]|\d+\.)\s+') { $nextIsItem = $true }
        if ($nextIsItem) {
          if ($script:ItemBuf) {
            [void]$html.Append((Convert-Inline ($script:ItemBuf.ToArray() -join ' ')))
            [void]$html.Append("</li>`n")
            $script:ItemBuf = $null
          }
        } else {
          Close-All
        }
      }
      $i++
      continue
    }

    [void]$para.Add($line.Trim())
    $i++
  }

  Flush-Para
  Close-All
  return @{ html = $html.ToString(); toc = $toc }
}

# page shell. __NAV__ / __TOC__ are inserted at the sidebar's indent.

$shellTemplate = @'
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>__TITLE__ &middot; Alpha __VERSION__</title>
<meta name="description" content="__DESC__">
<meta name="color-scheme" content="dark light">
<meta name="theme-color" content="#0f1115">
<script>(function(){try{var t=localStorage.getItem('alpha-theme');if(!t){t=(window.matchMedia&&window.matchMedia('(prefers-color-scheme: light)').matches)?'light':'dark';}document.documentElement.setAttribute('data-theme',t);}catch(e){document.documentElement.setAttribute('data-theme','dark');}})();</script>
<link rel="preconnect" href="https://cdnjs.cloudflare.com" crossorigin>
<link rel="stylesheet" href="assets/style.css">
<link rel="icon" href="data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'><rect width='64' height='64' rx='14' fill='%23111111'/><text x='32' y='43' text-anchor='middle' font-family='serif' font-size='42' font-weight='700' fill='white'>%CE%B1</text></svg>">
</head>
<body>
<a class="skip-link" href="#main">Skip to content</a>
<header class="topbar">
  <button type="button" class="icon-btn menu-btn" aria-label="Open navigation" aria-expanded="false" aria-controls="sidebar">
    <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M4 7h16M4 12h16M4 17h16"/></svg>
  </button>
  <a class="brand" href="index.html">
    <span class="logo" aria-hidden="true">&alpha;</span>
    <span class="brand-name">Alpha</span>
    <span class="ver">__VERSION__</span>
  </a>
  <span class="spacer"></span>
  <a class="icon-btn github-btn" href="https://github.com/adyoi/alpha-lang" target="_blank" rel="noopener noreferrer" aria-label="GitHub repository" title="GitHub">
    <svg viewBox="0 0 24 24" fill="currentColor" aria-hidden="true"><path d="M12 2C6.477 2 2 6.59 2 12.253c0 4.515 2.865 8.342 6.839 9.693.5.095.682-.221.682-.492 0-.242-.009-.885-.014-1.737-2.782.62-3.369-1.37-3.369-1.37-.455-1.185-1.11-1.5-1.11-1.5-.908-.637.069-.624.069-.624 1.003.072 1.531 1.056 1.531 1.056.892 1.565 2.341 1.113 2.91.851.091-.662.35-1.113.636-1.369-2.22-.259-4.555-1.139-4.555-5.07 0-1.12.39-2.036 1.03-2.754-.103-.26-.447-1.303.098-2.716 0 0 .84-.275 2.75 1.052A9.38 9.38 0 0 1 12 7.96c.85.004 1.705.118 2.504.346 1.909-1.327 2.748-1.052 2.748-1.052.546 1.413.202 2.456.1 2.716.64.718 1.028 1.634 1.028 2.754 0 3.941-2.339 4.808-4.566 5.062.359.317.679.943.679 1.9 0 1.371-.012 2.477-.012 2.815 0 .273.18.591.688.491C19.138 20.592 22 16.767 22 12.253 22 6.59 17.523 2 12 2Z"/></svg>
  </a>
  <button type="button" id="theme-toggle" class="icon-btn theme-btn" aria-label="Switch to light theme" title="Toggle theme">
    <svg class="icon-sun" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="12" cy="12" r="4.2"/><path d="M12 2v2.2M12 19.8V22M2 12h2.2M19.8 12H22M4.9 4.9l1.6 1.6M17.5 17.5l1.6 1.6M19.1 4.9l-1.6 1.6M6.5 17.5l-1.6 1.6"/></svg>
  </button>
</header>
<div class="layout">
  <nav class="sidebar" id="sidebar" aria-label="Documentation">
    <div class="search">
      <label class="sr-only" for="search-box">Search the docs</label>
      <div class="search-wrap">
        <svg class="search-icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><circle cx="11" cy="11" r="7"/><path d="M20 20l-3.5-3.5"/></svg>
        <input id="search-box" type="search" placeholder="Search docs..." autocomplete="off" spellcheck="false">
      </div>
      <div id="search-results" class="search-results" role="status" aria-live="polite"></div>
    </div>
__NAV__
__TOC__
  </nav>
  <div class="scrim" id="scrim" aria-hidden="true"></div>
  <main class="content" id="main">
    <article class="doc">
__BODY__
    </article>
__PREVNEXT__
    <footer class="pagefoot">
      <p class="foot-meta">__FOOTSRC__</p>
      <p class="foot-meta">Alpha __VERSION__ &middot; Built with <code>build_docs.ps1</code></p>
    </footer>
  </main>
</div>
<script src="assets/search.js"></script>
<script src="https://cdnjs.cloudflare.com/ajax/libs/prism/1.29.0/prism.min.js" defer></script>
<script src="https://cdnjs.cloudflare.com/ajax/libs/prism/1.29.0/plugins/autoloader/prism-autoloader.min.js" defer></script>
<script src="assets/app.js" defer></script>
</body>
</html>
'@


$styleCss = @'
/* ==========================================================
   Alpha docs — clean documentation theme
   Dark default, light alternate. Neutral surfaces + one accent.
   ========================================================== */
:root, [data-theme="dark"] {
  --bg: #0b0b0b;
  --bg-subtle: #141414;
  --bg-muted: #1c1c1c;
  --bg-elev: #1a1a1a;
  --fg: #f5f5f5;
  --fg-muted: #d4d4d4;
  --fg-faint: #b8b8b8;
  --border: #2e2e2e;
  --border-strong: #4a4a4a;
  --accent: #ffffff;
  --accent-soft: rgba(255,255,255,0.08);
  --accent-fg: #ffffff;
  --code-bg: #111111;
  --code-fg: #f0f0f0;
  --shadow: 0 1px 2px rgba(0,0,0,.35), 0 8px 24px rgba(0,0,0,.35);
  --shadow-sm: 0 1px 2px rgba(0,0,0,.25);
  --radius: 10px;
  --topbar-h: 60px;
}
[data-theme="light"] {
  --bg: #ffffff;
  --bg-subtle: #f7f7f7;
  --bg-muted: #f0f0f0;
  --bg-elev: #ffffff;
  --fg: #111111;
  --fg-muted: #333333;
  --fg-faint: #555555;
  --border: #d9d9d9;
  --border-strong: #bfbfbf;
  --accent: #111111;
  --accent-soft: rgba(0,0,0,0.06);
  --accent-fg: #000000;
  --code-bg: #f6f6f6;
  --code-fg: #111111;
  --shadow: 0 1px 2px rgba(0,0,0,.06), 0 8px 24px rgba(0,0,0,.08);
  --shadow-sm: 0 1px 2px rgba(0,0,0,.05);
}

*, *::before, *::after { box-sizing: border-box; }
html { scroll-behavior: smooth; }
[id] { scroll-margin-top: calc(var(--topbar-h) + 20px); }
body {
  margin: 0; background: var(--bg); color: var(--fg);
  font: 16px/1.7 -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif;
  -webkit-font-smoothing: antialiased; -moz-osx-font-smoothing: grayscale; text-rendering: optimizeLegibility;
}
a[href], button, summary, label[for] { cursor: pointer; }
button:disabled, [aria-disabled="true"] { cursor: not-allowed; }
a { color: var(--accent); text-decoration: none; text-underline-offset: 3px; }
a:hover { text-decoration: underline; }
img, svg { display: block; }
::selection { background: var(--accent); color: #fff; }
a:focus-visible, button:focus-visible, input:focus-visible, [tabindex]:focus-visible {
  outline: 2px solid var(--accent); outline-offset: 2px; border-radius: 4px;
}
.sr-only { position: absolute !important; width: 1px; height: 1px; padding: 0; margin: -1px; overflow: hidden; clip: rect(0 0 0 0); white-space: nowrap; border: 0; }
.skip-link { position: absolute; left: -9999px; top: 8px; z-index: 200; background: var(--accent); color: #fff; padding: 10px 16px; border-radius: 8px; font-weight: 600; box-shadow: var(--shadow); }
.skip-link:focus { left: 8px; text-decoration: none; }

.topbar {
  position: sticky; top: 0; z-index: 50; display: flex; align-items: center; gap: 12px;
  height: var(--topbar-h); padding: 0 20px;
  background: color-mix(in srgb, var(--bg) 88%, transparent);
  backdrop-filter: saturate(140%) blur(10px); -webkit-backdrop-filter: saturate(140%) blur(10px);
  border-bottom: 1px solid var(--border);
}
.brand { display: inline-flex; align-items: center; gap: 10px; font-weight: 700; color: var(--fg); font-size: 17px; letter-spacing: -0.01em; }
.brand:hover { text-decoration: none; color: var(--fg); }
.logo {
  display: inline-flex; align-items: center; justify-content: center;
  width: 32px; height: 32px; border-radius: 9px; line-height: 1; padding-bottom: 0.25em;
  background: #111111; color: #ffffff; font-size: 19px; font-weight: 700;
  box-shadow: inset 0 1px 0 rgba(255,255,255,.12);
}
[data-theme="light"] .logo { background: #ffffff; color: #111111; border: 1px solid #111111; box-shadow: none; }
.brand-name { font-weight: 700; }
.ver { font-size: 11px; font-weight: 600; color: var(--fg-muted); background: var(--bg-muted); border: 1px solid var(--border); border-radius: 999px; padding: 2px 9px; letter-spacing: 0.01em; }
.spacer { flex: 1; }
.icon-btn {
  display: inline-flex; align-items: center; justify-content: center; background: transparent; border: 1px solid var(--border); color: var(--fg-muted);
  border-radius: 8px; width: 38px; height: 38px; padding: 0; transition: background-color .15s ease, border-color .15s ease, color .15s ease;
}
.icon-btn:hover { background: var(--bg-muted); color: var(--fg); border-color: var(--border-strong); }
.icon-btn svg { width: 18px; height: 18px; }
.menu-btn { display: none; }

.layout { display: flex; min-height: calc(100vh - var(--topbar-h)); }
.sidebar {
  width: 280px; flex: 0 0 280px; background: var(--bg-subtle); border-right: 1px solid var(--border);
  padding: 0 14px 32px; position: sticky; top: var(--topbar-h); height: calc(100vh - var(--topbar-h)); overflow-y: auto;
  scrollbar-width: thin; scrollbar-color: var(--border-strong) transparent;
}
.sidebar::-webkit-scrollbar { width: 10px; }
.sidebar::-webkit-scrollbar-track { background: transparent; }
.sidebar::-webkit-scrollbar-thumb { background: var(--border-strong); border-radius: 999px; border: 3px solid var(--bg-subtle); }
.content { flex: 1; min-width: 0; padding: 32px 40px 56px; }
.doc { max-width: 860px; margin: 0 auto; min-width: 0; }

.search { position: sticky; top: 0; z-index: 3; background: var(--bg-subtle); margin: 0 -14px 10px; padding: 16px 14px 10px; }
.search-wrap { position: relative; }
.search-icon { position: absolute; left: 11px; top: 50%; transform: translateY(-50%); width: 16px; height: 16px; color: var(--fg-faint); pointer-events: none; }
.search input {
  width: 100%; padding: 10px 12px 10px 36px; border-radius: 8px; border: 1px solid var(--border); background: var(--bg); color: var(--fg);
  font: inherit; font-size: 14px; line-height: 1.4; outline: none; transition: border-color .15s ease, box-shadow .15s ease;
}
.search input::placeholder { color: var(--fg-faint); }
.search input:hover { border-color: var(--border-strong); }
.search input:focus { border-color: var(--accent); box-shadow: 0 0 0 3px var(--accent-soft); }
.search-results { margin-top: 8px; display: flex; flex-direction: column; gap: 2px; }
.search-results:empty { display: none; }
.search-hit { display: block; font-size: 13px; padding: 9px 10px; border-radius: 6px; color: var(--fg-muted); line-height: 1.4; }
.search-hit:hover { background: var(--bg-muted); color: var(--fg); text-decoration: none; }
.search-hit.none { color: var(--fg-faint); font-style: italic; }

.nav-list { list-style: none; margin: 0; padding: 0; }
.nav-group { margin-bottom: 14px; }
.nav-head { font-size: 11px; font-weight: 700; letter-spacing: .08em; text-transform: uppercase; color: var(--fg-faint); margin: 0; padding: 8px 10px 6px; }
.nav-items { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 2px; }
a.nav-link { display: block; padding: 8px 10px 8px 12px; border-radius: 7px; color: var(--fg-muted); font-size: 14px; line-height: 1.4; border-left: 2px solid transparent; transition: background-color .15s ease, color .15s ease, border-color .15s ease; }
a.nav-link:hover { background: var(--bg-muted); color: var(--fg); text-decoration: none; }
a.nav-link.active, a.nav-link[aria-current="page"] { color: var(--accent); background: var(--accent-soft); border-left-color: var(--accent); font-weight: 600; }

.toc { margin-top: 18px; border-top: 1px solid var(--border); padding-top: 10px; }
.toc ul { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 1px; }
.toc a { display: block; font-size: 13px; color: var(--fg-faint); padding: 6px 10px; border-radius: 6px; line-height: 1.4; transition: color .15s ease, background-color .15s ease; }
.toc a.lv3 { padding-left: 22px; }
.toc a:hover { color: var(--fg); background: var(--bg-muted); text-decoration: none; }
.toc a.active { color: var(--accent); font-weight: 600; }

.doc h1 { font-size: clamp(1.9rem, 3.5vw, 2.5rem); line-height: 1.2; margin: 0 0 0.7em; padding-bottom: 0.5em; border-bottom: 1px solid var(--border); letter-spacing: -0.02em; }
.doc h2 { font-size: 1.55rem; line-height: 1.3; margin: 2em 0 0.7em; padding-bottom: 0.4em; border-bottom: 1px solid var(--border); letter-spacing: -0.01em; }
.doc h3 { font-size: 1.2rem; line-height: 1.35; margin: 1.7em 0 0.6em; }
.doc h4 { font-size: 1.02rem; margin: 1.4em 0 0.5em; color: var(--fg-muted); }
.doc p { margin: 0.9em 0; }
.doc ul, .doc ol { padding-left: 1.6em; margin: 0.9em 0; }
.doc li { margin: 0.35em 0; }
.doc li > ul, .doc li > ol { margin: 0.3em 0; }
.doc hr { border: none; border-top: 1px solid var(--border); margin: 2.2em 0; }
.doc strong { color: var(--fg); font-weight: 650; }
.doc blockquote { margin: 1.2em 0; padding: 0.8em 1.1em; color: var(--fg-muted); border-left: 3px solid var(--accent); background: var(--bg-subtle); border-radius: 0 8px 8px 0; }
.doc blockquote p { margin: 0.4em 0; }

.doc code { background: var(--bg-muted); border: 1px solid var(--border); padding: 0.15em 0.45em; border-radius: 5px; font-size: 0.875em; color: var(--fg); font-family: ui-monospace, SFMono-Regular, "Cascadia Code", Consolas, "Liberation Mono", Menlo, monospace; word-break: break-word; }
.doc pre code { background: transparent; border: none; padding: 0; font-size: inherit; color: inherit; word-break: normal; }

.code-wrap { margin: 1.2em 0; border: 1px solid var(--border); border-radius: var(--radius); background: var(--code-bg); overflow: hidden; box-shadow: var(--shadow-sm); }
.code-bar { display: flex; align-items: center; justify-content: space-between; gap: 12px; padding: 8px 12px 8px 14px; background: var(--bg-muted); border-bottom: 1px solid var(--border); min-height: 40px; }
.code-lang { font-size: 11px; font-weight: 700; letter-spacing: .06em; text-transform: uppercase; color: var(--fg-faint); font-family: ui-monospace, SFMono-Regular, Consolas, monospace; }
.copy-btn { font: inherit; font-size: 12px; font-weight: 600; line-height: 1; color: var(--fg-muted); background: transparent; border: 1px solid var(--border); border-radius: 6px; padding: 6px 10px; min-height: 28px; transition: background-color .15s ease, color .15s ease, border-color .15s ease; }
.copy-btn:hover { background: var(--bg-subtle); color: var(--fg); border-color: var(--border-strong); }
.copy-btn.copied { color: #1a9a5a; border-color: #1a9a5a44; background: rgba(26,154,90,.08); }
.doc pre.code { margin: 0; padding: 16px 18px; overflow-x: auto; line-height: 1.6; background: transparent; border: none; border-radius: 0; font-size: 0.86rem; font-family: ui-monospace, SFMono-Regular, "Cascadia Code", Consolas, "Liberation Mono", Menlo, monospace; color: var(--code-fg); }

/* Prism token overrides for light theme (dark uses Prism tomorrow via default colors in our scheme) */
.code-wrap pre[class*="language-"], .code-wrap code[class*="language-"] { background: transparent; text-shadow: none; font-family: ui-monospace, SFMono-Regular, "Cascadia Code", Consolas, "Liberation Mono", Menlo, monospace; font-size: 0.86rem; line-height: 1.6; }
[data-theme="light"] .token.comment, [data-theme="light"] .token.prolog, [data-theme="light"] .token.doctype, [data-theme="light"] .token.cdata { color: #6e7781; }
[data-theme="light"] .token.punctuation { color: #57606a; }
[data-theme="light"] .token.property, [data-theme="light"] .token.tag, [data-theme="light"] .token.boolean, [data-theme="light"] .token.number, [data-theme="light"] .token.constant, [data-theme="light"] .token.symbol { color: #0550ae; }
[data-theme="light"] .token.selector, [data-theme="light"] .token.attr-name, [data-theme="light"] .token.string, [data-theme="light"] .token.char, [data-theme="light"] .token.builtin { color: #0a7a45; }
[data-theme="light"] .token.operator, [data-theme="light"] .token.entity, [data-theme="light"] .token.url, [data-theme="light"] .token.variable { color: #953800; }
[data-theme="light"] .token.atrule, [data-theme="light"] .token.attr-value, [data-theme="light"] .token.keyword { color: #8250df; }
[data-theme="light"] .token.function, [data-theme="light"] .token.class-name { color: #953800; }
/* Dark theme token colors (self-contained, no external prism css needed) */
[data-theme="dark"] .token.comment, [data-theme="dark"] .token.prolog, [data-theme="dark"] .token.doctype, [data-theme="dark"] .token.cdata { color: #8b949e; }
[data-theme="dark"] .token.punctuation { color: #c9d1d9; }
[data-theme="dark"] .token.property, [data-theme="dark"] .token.tag, [data-theme="dark"] .token.boolean, [data-theme="dark"] .token.number, [data-theme="dark"] .token.constant, [data-theme="dark"] .token.symbol { color: #79c0ff; }
[data-theme="dark"] .token.selector, [data-theme="dark"] .token.attr-name, [data-theme="dark"] .token.string, [data-theme="dark"] .token.char, [data-theme="dark"] .token.builtin { color: #a5d6a7; }
[data-theme="dark"] .token.operator, [data-theme="dark"] .token.entity, [data-theme="dark"] .token.url, [data-theme="dark"] .token.variable { color: #ffa657; }
[data-theme="dark"] .token.atrule, [data-theme="dark"] .token.attr-value, [data-theme="dark"] .token.keyword { color: #d2a8ff; }
[data-theme="dark"] .token.function, [data-theme="dark"] .token.class-name { color: #ffa657; }

.doc table { border-collapse: separate; border-spacing: 0; width: 100%; margin: 1.2em 0; font-size: 0.92em; overflow-x: auto; border: 1px solid var(--border); border-radius: 8px; }
.doc th, .doc td { padding: 10px 14px; text-align: left; vertical-align: top; }
.doc th { background: var(--bg-muted); font-weight: 650; color: var(--fg); border-bottom: 1px solid var(--border); }
.doc td { border-bottom: 1px solid var(--border); }
.doc tr:last-child td { border-bottom: none; }
.doc tbody tr:hover { background: color-mix(in srgb, var(--bg-muted) 60%, transparent); }

.prevnext { display: flex; gap: 14px; max-width: 860px; margin: 48px auto 0; }
.prevnext a { flex: 1; min-width: 0; border: 1px solid var(--border); border-radius: 10px; padding: 14px 16px; background: var(--bg-subtle); color: var(--fg-muted); font-size: 14px; transition: border-color .15s ease, background-color .15s ease; }
.prevnext a:hover { border-color: var(--accent); color: var(--fg); text-decoration: none; background: var(--bg-muted); }
.prevnext .pn-label { display: block; font-size: 11px; text-transform: uppercase; letter-spacing: .06em; color: var(--fg-faint); margin-bottom: 4px; }
.prevnext .next { text-align: right; }
.pagefoot { max-width: 860px; margin: 36px auto 0; padding-top: 18px; border-top: 1px solid var(--border); display: flex; justify-content: space-between; gap: 16px; flex-wrap: wrap; color: var(--fg-faint); font-size: 13px; }
.pagefoot p { margin: 0; }
.foot-meta { color: var(--fg-faint); }

/* Home */
.hero { text-align: center; padding: 28px 0 20px; margin-bottom: 8px; }
.hero .big-logo { display: inline-flex; align-items: center; justify-content: center; width: 98px; height: 98px; border-radius: 18px; background: #111111; color: #ffffff; font-size: 42px; font-weight: 700; margin-bottom: 20px; line-height: 1; padding-bottom: 0.3em; }
[data-theme="light"] .hero .big-logo { background: #ffffff; color: #111111; border: 1px solid #111111; box-shadow: none; }
.hero h1 { border: none; margin: 0 0 10px; font-size: clamp(2rem, 4vw, 2.8rem); letter-spacing: -0.03em; padding-bottom: 0; }
.hero .tagline { color: var(--fg-muted); font-size: 1.1rem; line-height: 1.7; max-width: 680px; margin: 0 auto 18px; }
.hero-meta { color: var(--fg-faint); font-size: 0.92rem; line-height: 1.7; margin-left: auto; margin-right: auto; text-align: center; margin-top: 0; margin-bottom: 20px; }
.hero-actions { display: flex; gap: 12px; justify-content: center; flex-wrap: wrap; margin-top: 22px; }
.btn { display: inline-flex; align-items: center; gap: 8px; padding: 10px 18px; border-radius: 8px; font-size: 14px; font-weight: 600; border: 1px solid var(--border); text-decoration: none; transition: background-color .15s ease, border-color .15s ease, color .15s ease, transform .15s ease; }
.btn:hover { text-decoration: none; transform: translateY(-1px); }
.btn-primary { background: var(--fg); color: var(--bg); border-color: var(--fg); }
.btn-primary:hover { opacity: 0.88; color: var(--bg); }
.btn-secondary { background: var(--bg-muted); color: var(--fg); }
.btn-secondary:hover { border-color: var(--border-strong); background: var(--bg-elev); }

.section-head { font-size: 1.35rem; margin: 2.2em 0 0.8em; letter-spacing: -0.01em; }
.cards-2 { display: grid; grid-template-columns: repeat(auto-fit, minmax(260px, 1fr)); gap: 16px; margin: 1em 0 1.6em; }
.card-lead { background: var(--bg-subtle); border: 1px solid var(--border); border-radius: 12px; padding: 22px 22px 20px; transition: border-color .15s ease, box-shadow .15s ease; }
.card-lead:hover { border-color: var(--border-strong); box-shadow: var(--shadow-sm); }
.card-lead h3 { margin: 0 0 8px; font-size: 1.1rem; letter-spacing: -0.01em; }
.card-lead p { margin: 0 0 14px; color: var(--fg-muted); font-size: 0.94rem; line-height: 1.65; }
.card-lead .go { font-weight: 600; font-size: 0.94rem; }
.card-lead .go::after { content: " \2192"; }

.ref-list { list-style: none; margin: 0.8em 0 1.6em; padding: 0; border: 1px solid var(--border); border-radius: 12px; overflow: hidden; background: var(--bg-subtle); }
.ref-list li { margin: 0; padding: 0; border-top: 1px solid var(--border); }
.ref-list li:first-child { border-top: none; }
.ref-list li a.ref-name { display: inline-block; padding: 14px 18px 0; font-weight: 600; color: var(--accent); text-decoration: none; }
.ref-list li a.ref-name:hover { text-decoration: underline; }
.ref-list .ref-desc { display: block; padding: 4px 18px 14px; color: var(--fg-muted); font-size: 0.9rem; line-height: 1.6; }
.ref-list li:hover { background: color-mix(in srgb, var(--accent) 6%, transparent); }
@media (min-width: 720px) {
  .ref-list li { display: grid; grid-template-columns: minmax(160px, 220px) 1fr; align-items: baseline; gap: 8px 16px; padding: 12px 18px; }
  .ref-list li a.ref-name { padding: 0; }
  .ref-list .ref-desc { padding: 0; margin: 0; }
}

.scrim { display: none; }
@media (max-width: 960px) {
  .menu-btn { display: inline-flex; }
  .sidebar { position: fixed; left: 0; top: var(--topbar-h); bottom: 0; z-index: 40; width: min(320px, calc(100vw - 24px)); transform: translateX(-105%); transition: transform .2s ease; box-shadow: var(--shadow); border-right: 1px solid var(--border); }
  body.nav-open .sidebar { transform: none; }
  .scrim { display: block; position: fixed; inset: var(--topbar-h) 0 0 0; background: rgba(0,0,0,.45); opacity: 0; pointer-events: none; transition: opacity .2s ease; z-index: 35; }
  body.nav-open .scrim { opacity: 1; pointer-events: auto; }
  .content { padding: 24px 20px 48px; }
}
@media (max-width: 640px) {
  .topbar { padding: 0 14px; }
  .content { padding: 20px 16px 40px; }
  .doc h1 { font-size: 1.8rem; }
  .doc h2 { font-size: 1.35rem; }
  .prevnext { flex-direction: column; }
  .prevnext .next { text-align: left; }
  .hero { padding-top: 18px; }
}
@media (prefers-reduced-motion: reduce) {
  html { scroll-behavior: auto; }
  *, *::before, *::after { transition: none !important; animation: none !important; }
}
@media print {
  .topbar, .sidebar, .prevnext, .scrim, .skip-link, .copy-btn { display: none !important; }
  .content { padding: 0; }
  .doc { max-width: none; }
  .code-wrap { break-inside: avoid; }
}
'@


$appJs = @'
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
'@


function Build-Nav($activeSlug) {
  $sb = New-Object System.Text.StringBuilder
  [void]$sb.Append("    <ul class=`"nav-list`">`n")
  $lastGroup = ''
  foreach ($p in $pages) {
    if ($p.group -ne $lastGroup) {
      if ($lastGroup -ne '') { [void]$sb.Append("        </ul>`n      </li>`n") }
      $gid = $p.group.ToLowerInvariant() -replace '[^a-z0-9]+', '-'
      [void]$sb.Append("      <li class=`"nav-group`">`n")
      [void]$sb.Append("        <p class=`"nav-head`" id=`"navgroup-$gid`">$($p.group)</p>`n")
      [void]$sb.Append("        <ul class=`"nav-items`" aria-labelledby=`"navgroup-$gid`">`n")
      $lastGroup = $p.group
    }
    $cur = ''
    if ($p.slug -eq $activeSlug) { $cur = ' aria-current="page"' }
    [void]$sb.Append("          <li><a class=`"nav-link`" href=`"$($p.slug).html`"$cur>$($p.title)</a></li>`n")
  }
  if ($lastGroup -ne '') { [void]$sb.Append("        </ul>`n      </li>`n") }
  [void]$sb.Append("    </ul>`n")
  return $sb.ToString()
}

function Build-Toc($toc) {
  if (-not $toc -or $toc.Count -eq 0) { return '' }
  $sb = New-Object System.Text.StringBuilder
  [void]$sb.Append("    <section class=`"toc`" aria-labelledby=`"tochead`">`n")
  [void]$sb.Append("      <p class=`"nav-head`" id=`"tochead`">On this page</p>`n")
  [void]$sb.Append("      <ul>`n")
  foreach ($t in $toc) {
    $lv = 'lv2'
    if ($t.level -eq 3) { $lv = 'lv3' }
    [void]$sb.Append("        <li><a class=`"$lv`" href=`"#$($t.id)`">$($t.text)</a></li>`n")
  }
  [void]$sb.Append("      </ul>`n")
  [void]$sb.Append("    </section>`n")
  return $sb.ToString()
}

function Render-Shell($page, $bodyHtml, $toc, $prevNextHtml, $footSrc) {
  $out = $shellTemplate
  $out = $out.Replace('__TITLE__', $page.title)
  $out = $out.Replace('__DESC__', "$($page.title) - Alpha language docs (v$VERSION)")
  $out = $out.Replace('__NAV__', (Build-Nav $page.slug))
  $out = $out.Replace('__TOC__', (Build-Toc $toc))
  $out = $out.Replace('__BODY__', $bodyHtml)
  $out = $out.Replace('__PREVNEXT__', $prevNextHtml)
  $out = $out.Replace('__FOOTSRC__', $footSrc)
  $out = $out.Replace('__VERSION__', $VERSION)
  $out = $out.Replace('__TESTCOUNT__', [string]$TESTCOUNT)
  $out = $out.Replace('__VALIDCOUNT__', [string]$VALIDCOUNT)
  $out = $out.Replace('__INVALIDCOUNT__', [string]$INVALIDCOUNT)
  $out = $out.Replace('__VMCOUNT__', [string]$VMCOUNT)
  $out = $out.Replace('__RELEASECOUNT__', [string]$RELEASECOUNT)
  return $out
}

function Render-PrevNext($idx) {
  $sb = New-Object System.Text.StringBuilder
  [void]$sb.Append("    <nav class=`"prevnext`" aria-label=`"Page pagination`">`n")
  if ($idx -gt 0) {
    $pv = $pages[$idx - 1]
    [void]$sb.Append("      <a href=`"$($pv.slug).html`" rel=`"prev`"><span class=`"pn-label`">Previous</span>$($pv.title)</a>`n")
  } else {
    [void]$sb.Append("      <span></span>`n")
  }
  if ($idx -lt ($pages.Count - 1)) {
    $nx = $pages[$idx + 1]
    [void]$sb.Append("      <a class=`"next`" href=`"$($nx.slug).html`" rel=`"next`"><span class=`"pn-label`">Next</span>$($nx.title)</a>`n")
  }
  [void]$sb.Append("    </nav>`n")
  return $sb.ToString()
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

# build every page
$searchModel = New-Object System.Collections.ArrayList

$frag_getting_started = @'
<div class="doc-hero">
  <p align="center"><img src="logo.svg" alt="Alpha logo" width="120" height="120"></p>
  <h1 align="center">Getting Started</h1>
  <p align="center"><strong>A small, dependency-free C-like language in C11.</strong></p>
</div>
<p>Alpha is a small, C-like programming language with a tree-walking interpreter written in C11. The core is intentionally dependency-free and portable: C-familiar syntax, automatic memory, bounds-checked access, and explicit runtime errors.</p>
<ul>
  <li>Reference: <a href="language.html">Language</a> | <a href="builtins.html">Builtins</a> | <a href="assumptions.html">Assumptions</a> | <a href="changelog.html">Changelog</a></li>
  <li>Readiness: <a href="platform.html">Platform</a> | <a href="pqc.html">PQC</a> | <a href="systems.html">Systems</a></li>
</ul>
<h2 id="highlights">Highlights</h2>
<ul>
  <li><strong>C-like syntax</strong>: <code>int x = 5;</code>, <code>{ }</code> blocks, <code>if/else</code>, <code>while</code>, <code>for</code>, <code>return</code>, <code>&amp;&amp; || !</code>, comments.</li>
  <li><strong>Safe semantics</strong>: no manual memory management, bounds-checked indexing, explicit runtime errors, immutable strings.</li>
  <li><strong>Types</strong>: <code>int</code>, <code>float</code>, <code>bool</code>, <code>string</code>, <code>array</code>, <code>func</code>, <code>void</code>, <code>struct</code>.</li>
  <li><strong>Multiple execution paths</strong>: interpreter, bytecode VM (<code>--vm</code>), AOT C (<code>--aot-c</code>), WASM WAT (<code>--wasm</code>), disasm/verify, JIT scaffold.</li>
  <li><strong>Effects/capabilities</strong>: typed <code>effects</code> + <code>needs/provide</code>.</li>
  <li><strong>Zero-dep foundations</strong>: SHA3/SHAKE PQC builtins and TCP/UDP/DNS socket builtins (WinSock2/POSIX).</li>
</ul>
<h2 id="build">Build</h2>
<p>Requires a <strong>C11 compiler</strong>.</p>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">sh</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-sh" data-lang="sh">cmake -S . -B build
cmake --build build
# binary: build/alpha (Windows: build/alpha.exe)</code></pre></div>
<p>Windows (MinGW-w64):</p>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">powershell</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-powershell" data-lang="powershell">powershell -ExecutionPolicy Bypass -File build.ps1</code></pre></div>
<h2 id="run">Run</h2>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">sh</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-sh" data-lang="sh">alpha path/to/program.alpha              # interpreter (default)
alpha --vm path/to/program.alpha         # bytecode VM (subset)
alpha --aot-c path/to/program.alpha out.c
alpha --wasm path/to/program.alpha out.wat
alpha --disasm path/to/program.alpha
alpha --verify path/to/program.alpha
alpha --check path/to/program.alpha
alpha -e 'println(2 + 3);'
alpha --repl
alpha --version</code></pre></div>
<h2 id="wasm-pqc-sockets">WASM / PQC / Sockets</h2>
<ul>
  <li><strong>WASM</strong>: <code>alpha --wasm program.alpha out.wat</code> (self-contained WAT subset). Demo: <code>web/index.html</code>.</li>
  <li><strong>PQC (FIPS 202, zero-dep)</strong>: <code>sha3_256(str)</code>, <code>sha3_512(str)</code>, <code>shake256(str, out_len)</code>.</li>
  <li><strong>Sockets (zero-dep)</strong>: <code>tcp_connect/listen/accept/send/recv/close</code>, <code>udp_socket/bind/sendto/recvfrom</code>, <code>dns_resolve</code>.</li>
</ul>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">alpha</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-clike" data-lang="alpha">println(sha3_256("abc"));
var fd = udp_socket();
println(fd &gt;= 0);
tcp_close(fd);</code></pre></div>
<h2 id="testing">Testing</h2>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">powershell</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-powershell" data-lang="powershell">powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1 -Alpha .\build\alpha.exe</code></pre></div>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">sh</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-sh" data-lang="sh">sh tests/run_tests.sh ./build/alpha</code></pre></div>
<h2 id="documentation">Documentation</h2>
<p>Source markdown lives at the repo root; regenerate the GitHub Pages site with:</p>
<div class="code-wrap"><div class="code-bar"><span class="code-lang">sh</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div><pre class="code"><code class="language-sh" data-lang="sh">powershell -ExecutionPolicy Bypass -File build_docs.ps1</code></pre></div>
'@

$frag_home = @'
<section class="hero">
  <div class="big-logo" aria-hidden="true">&alpha;</div>
  <h1>Alpha</h1>
  <p class="tagline">
    A small C-like language with a tree-walking interpreter in C11.
    Safe semantics, automatic memory, explicit runtime errors, and zero
    dependencies. One language, four execution engines.
  </p>
  <p class="hero-meta">C11 &middot; Zero dependencies &middot; __TESTCOUNT__ golden tests &middot; Four execution engines &middot; Structs, methods, closures</p>
  <div class="hero-actions">
    <a class="btn btn-primary" href="getting-started.html">Get started</a>
    <a class="btn btn-secondary" href="language.html">Language reference</a>
  </div>
</section>

<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">alpha</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-clike">bool is_prime(int n) {
    if (n &lt;= 1) { return false; }
    if (n == 2) { return true; }
    if (n % 2 == 0) { return false; }
    for (var i in range(3, isqrt(n) + 1, 2)) {
        if (n % i == 0) { return false; }
    }
    return true;
}

array prima = [];
array bukan_prima = [];
for (var n in range(1, 100)) {
    if (is_prime(n)) { push(prima, n); } else { push(bukan_prima, n); }
}
println("Bilangan prima: " + to_string(prima));
println("Bukan prima:    " + to_string(bukan_prima));</code></pre>
</div>

<h2 class="section-head" id="start">Start here</h2>
<div class="cards-2">
  <div class="card-lead">
    <h3>Getting Started</h3>
    <p>Build the interpreter with one command, run your first program, and learn the project layout.</p>
    <a class="go" href="getting-started.html">Open the guide</a>
  </div>
  <div class="card-lead">
    <h3>Language Reference</h3>
    <p>Types, structs, methods, closures, enums, modules, and every operator, with runnable examples.</p>
    <a class="go" href="language.html">Read the reference</a>
  </div>
</div>

<h2 class="section-head" id="reference">Reference</h2>
<ul class="ref-list">
  <li><a class="ref-name" href="builtins.html">Builtins</a><span class="ref-desc">204 builtins, 260 names. Strings, arrays, math, statistics, JSON, file I/O.</span></li>
  <li><a class="ref-name" href="libraries.html">Libraries</a><span class="ref-desc">Pure-Alpha modules: result, logging, paths, env, middleware, forms, DNS, events.</span></li>
  <li><a class="ref-name" href="cli.html">CLI Reference</a><span class="ref-desc">Every flag, execution mode, and exit code of the alpha binary.</span></li>
  <li><a class="ref-name" href="testing.html">Testing</a><span class="ref-desc">The golden suite: __TESTCOUNT__ tests, conventions, and how to add one.</span></li>
</ul>

<h2 class="section-head" id="project">Project</h2>
<ul class="ref-list">
  <li><a class="ref-name" href="roadmap.html">Roadmap</a><span class="ref-desc">Engine phases, positioning against Go/Rust/Blood, and the next increment.</span></li>
  <li><a class="ref-name" href="systems.html">Systems readiness</a><span class="ref-desc">Kernel, firmware, IoT, ICS, microcontroller scope.</span></li>
  <li><a class="ref-name" href="pqc.html">PQC readiness</a><span class="ref-desc">SHA3/SHAKE now, ML-KEM/ML-DSA/SLH-DSA roadmap.</span></li>
  <li><a class="ref-name" href="platform.html">Web / Desktop / Mobile</a><span class="ref-desc">WASM emit, AOT-to-C packaging, mobile cross-compile path.</span></li>
  <li><a class="ref-name" href="audit.html">Audit</a><span class="ref-desc">Full-project findings and the remediation log, v0.1.246 onward.</span></li>
  <li><a class="ref-name" href="assumptions.html">Assumptions</a><span class="ref-desc">Design goals, semantics, known limitations, and where Alpha stands.</span></li>
  <li><a class="ref-name" href="changelog.html">Changelog</a><span class="ref-desc">__RELEASECOUNT__ releases, newest first.</span></li>
</ul>

<h2 class="section-head" id="quick-start">Quick start</h2>
<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">powershell</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-powershell"># Windows (MinGW-w64 gcc):
.\build.ps1

# or CMake (any platform):
cmake -S . -B build
cmake --build build

# run:
.\build\alpha.exe examples\hello.alpha
.\build\alpha.exe --vm examples\fizzbuzz.alpha
.\build\alpha.exe --aot-c examples\factorial.alpha out.c

# regenerate this docs site:
powershell -ExecutionPolicy Bypass -File build_docs.ps1</code></pre>
</div>
'@

$frag_cli = @'
<h1>CLI Reference</h1>
<p>Complete command-line surface of the <code>alpha</code> binary
(v__VERSION__). Flags are <strong>mutually exclusive</strong>: only the
first argument is a mode flag; everything after the program file (or
output path) is passed to the program and exposed via
<code>args()</code>.</p>

<h2 id="modes">Execution modes</h2>
<table>
<thead>
<tr><th>Command</th><th>Description</th></tr>
</thead>
<tbody>
<tr><td><code>alpha &lt;file.alpha&gt; [args...]</code></td><td>Run via the tree-walking interpreter (default).</td></tr>
<tr><td><code>alpha --vm &lt;file.alpha&gt; [args...]</code></td><td>Bytecode VM (supported subset; falls back to the interpreter).</td></tr>
<tr><td><code>alpha --jit &lt;file.alpha&gt;</code></td><td>JIT scaffold: reports unavailability, runs the VM.</td></tr>
<tr><td><code>alpha --aot-c &lt;file.alpha&gt; &lt;out.c&gt;</code></td><td>Emit self-contained C for the VM subset (compile it yourself with gcc/cc).</td></tr>
<tr><td><code>alpha --disasm &lt;file.alpha&gt;</code></td><td>Disassemble the (IR-optimized) bytecode subset.</td></tr>
<tr><td><code>alpha --verify &lt;file.alpha&gt;</code></td><td>Verify bytecode stack balance (abstract interpretation).</td></tr>
<tr><td><code>alpha --check &lt;file.alpha&gt;</code></td><td>Parse only, prints <code>ok: &lt;file&gt;</code>.</td></tr>
<tr><td><code>alpha -e (--eval) &lt;code&gt;</code></td><td>Evaluate source given on the command line.</td></tr>
<tr><td><code>alpha --repl</code></td><td>Interactive REPL (interpreter) with <code>history</code>, <code>clear</code>, <code>exit</code>.</td></tr>
<tr><td><code>alpha --version (-v)</code></td><td>Print <code>Alpha &lt;version&gt;</code>.</td></tr>
<tr><td><code>alpha --help (-h)</code></td><td>Show usage.</td></tr>
</tbody>
</table>

<h2 id="exit-codes">Exit codes</h2>
<ul>
  <li><code>0</code>: success, or the <code>int</code> returned by
    <code>int main()</code> (auto-called after top-level code; the VM
    propagates it too since v0.1.246).</li>
  <li><code>1</code>: runtime error (message + line on stderr), or
    <code>exit(code)</code> from the program.</li>
  <li><code>2</code>: usage error, unreadable file, parse error,
    VM/AOT verify failure, unwritable AOT output.</li>
</ul>

<h2 id="examples">Examples</h2>
<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">bash</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-bash">alpha examples/hello.alpha
alpha examples/args.alpha foo bar        # args() inside the program
alpha --vm examples/fizzbuzz.alpha
alpha --aot-c examples/structs.alpha out.c
alpha --disasm examples/hello.alpha
alpha --verify tests/valid/255_try_catch_vm.alpha
alpha -e 'println("hi " + to_string(6 * 7));'
alpha --repl</code></pre>
</div>

<h2 id="platform">Platform notes</h2>
<ul>
  <li>Windows binary name is <code>alpha.exe</code>; the CMake build
    links <code>user32</code>/<code>shell32</code> for the
    <code>win32_msgbox</code> / <code>win32_shell_open</code> builtins
    (Windows-only; runtime error elsewhere).</li>
  <li><code>cwd()</code> and <code>now()</code> work on all platforms.</li>
  <li>POSIX build: <code>sh build.sh</code> (cc/gcc, <code>-lm</code>);
    Windows direct build: <code>build.ps1</code> (MinGW-w64).</li>
</ul>

<h2 id="fallback">Fallback behaviour</h2>
<ul>
  <li><code>--vm</code>/<code>--jit</code>: compile failure &rarr; the
    whole program runs in the interpreter; verify failure &rarr;
    interpreter (with a message); VM runtime error &rarr; interpreter
    re-runs the program.</li>
  <li><code>--jit</code>: the JIT is a scaffold
    (<code>jit_available()</code> is always 0): a notice is printed
    and the VM runs.</li>
  <li><code>--aot-c</code>: unsupported subset &rarr; exit 2;
    otherwise the emitted C is standalone (embeds the bytecode + a
    mini-VM; no interpreter linkage yet).</li>
</ul>
'@

$frag_samples = @'
<h1>Samples</h1>
<p>Runnable Alpha samples. Each one is a file in <code>examples/</code>; the
output shown is what <code>alpha examples/&lt;file&gt;.alpha</code> prints.
More idioms and programs will land here as the language grows.</p>

<h2 id="primes">Primes</h2>
<p>Trial division: test every number below 100 for primality, collect the
primes and the non-primes, then check one large even number. The integer
square root bounds the divisor loop, so the check stays cheap.</p>

<h3 id="primes-source">Source (<code>examples/primes.alpha</code>)</h3>
<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">alpha</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-clike">bool is_prime(int n) {
    if (n &lt;= 1) { return false; }
    if (n == 2) { return true; }
    if (n % 2 == 0) { return false; }
    for (var i in range(3, isqrt(n) + 1, 2)) {
        if (n % i == 0) { return false; }
    }
    return true;
}

array prima = [];
array bukan_prima = [];
for (var k in range(1, 100)) {
    if (is_prime(k)) { push(prima, k); } else { push(bukan_prima, k); }
}
println("Bilangan prima: " + to_string(prima));
println("Bukan prima:    " + to_string(bukan_prima));

var n = 999888777666;
println("Bilangan: ${n}");
println("Apakah GENAP? ${n % 2 == 0}");
println("Apakah PRIMA? ${is_prime(n)}");</code></pre>
</div>

<h3 id="primes-output">Output</h3>
<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">text</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-text">Bilangan prima: [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89, 97]
Bukan prima:    [1, 4, 6, 8, 9, 10, 12, 14, 15, 16, 18, 20, 21, 22, 24, 25, 26, 27, 28, 30, 32, 33, 34, 35, 36, 38, 39, 40, 42, 44, 45, 46, 48, 49, 50, 51, 52, 54, 55, 56, 57, 58, 60, 62, 63, 64, 65, 66, 68, 69, 70, 72, 74, 75, 76, 77, 78, 80, 81, 82, 84, 85, 86, 87, 88, 90, 91, 92, 93, 94, 95, 96, 98, 99]
Bilangan: 999888777666
Apakah GENAP? true
Apakah PRIMA? false</code></pre>
</div>

<h3 id="primes-notes">Notes</h3>
<ul>
  <li><code>isqrt(n)</code> gives the integer square root, corrected for
    float rounding; <code>sqrt</code> alone returns a float.</li>
  <li><code>range(3, n, 2)</code> steps by 2, and
    <code>for (var i in ...)</code> iterates the range directly.</li>
  <li><code>push(arr, v)</code> appends to an array; arrays are
    reference-shared, so both <code>prima</code> and <code>bukan_prima</code>
    mutate in place.</li>
  <li><code>"...${expr}"</code> interpolates any expression into a string,
    which is how the boolean results print.</li>
</ul>
'@

$frag_testing = @'
<h1>Testing</h1>
<p>The golden-output suite is the safety net for every change:
<strong>__TESTCOUNT__ tests</strong> (__VALIDCOUNT__ valid incl. __VMCOUNT__ VM + __INVALIDCOUNT__ invalid), all
passing as of v__VERSION__. Run it from the repository root (tests use
relative paths such as <code>tests/fixtures/io.txt</code>).</p>

<h2 id="suite">Suite layout</h2>
<ul>
  <li><code>tests/valid/NNN_name.alpha</code> + <code>NNN_name.expected</code>: stdout must match exactly (CRLF/LF and trailing newlines are normalized by the runners).</li>
  <li><code>tests/invalid/NNN_name.alpha</code> + <code>NNN_name.expected_msg</code>: the process must exit nonzero and stderr must contain the message.</li>
  <li>Tests named <code>*_vm</code> run on the bytecode VM (<code>--vm</code>) after a <code>--verify</code> stack-balance check, so compiler bugs fail the suite directly.</li>
  <li><code>tests/fixtures/io.txt</code> is the file-I/O test input; <code>tests/valid/modules/</code> + <code>tests/invalid/modules/</code> hold the <code>import</code> tests (shared globals, cycles).</li>
  <li>Unique numeric prefixes matter: 219/220/221 once collided and were renumbered to 260/261/262.</li>
</ul>

<h2 id="runners">Runners</h2>
<div class="code-wrap">
  <div class="code-bar"><span class="code-lang">powershell</span><button type="button" class="copy-btn" aria-label="Copy code">Copy</button></div>
  <pre class="code"><code class="language-powershell"># PowerShell (Windows; used by CTest too):
powershell -ExecutionPolicy Bypass -File tests\run_tests.ps1 [-Alpha build\alpha.exe]

# POSIX sh (needs sh + grep + sed):
sh tests/run_tests.sh ./alpha

# CTest (after a CMake build):
ctest --test-dir build

# benchmarks (median of N runs; interp vs vm vs aot-C):
powershell -ExecutionPolicy Bypass -File benchmarks\run_benchmarks.ps1 [-Runs 5]</code></pre>
</div>

<h2 id="conventions">Conventions and gotchas</h2>
<ul>
  <li><strong>Determinism</strong>: seed <code>srand()</code> when a test exercises <code>rand</code>/<code>shuffle</code>/<code>pick</code> (since v0.1.246 they are clock-seeded on first use otherwise).</li>
  <li><strong>VM coverage</strong>: to test a feature on the VM, name the test <code>NNN_name_vm.alpha</code>; unsupported subsets fall back to the interpreter (output still matches, the VM path is exercised whenever it compiles).</li>
  <li><strong>Messages</strong>: runtime errors are <code>alpha: runtime error at line N: msg</code> (interpreter) / <code>VM error at line N: msg</code> (VM); builtin messages are aligned between both engines since v0.1.247.</li>
  <li><strong>Docs</strong>: regenerate the site after touching any markdown: <code>powershell -ExecutionPolicy Bypass -File build_docs.ps1</code>.</li>
</ul>

<h2 id="adding">Adding a test</h2>
<ol>
  <li>Write <code>tests\valid\NNN_feature.alpha</code> (or <code>NNN_feature_vm.alpha</code> for VM coverage).</li>
  <li>Run it and capture the output: <code>build\alpha.exe tests\valid\NNN_feature.alpha &gt; tests\valid\NNN_feature.expected</code>.</li>
  <li>For errors: add the invalid twin + <code>NNN_feature.expected_msg</code> (stderr substring).</li>
  <li>Run the suite; everything must stay green.</li>
</ol>
'@

for ($pi = 0; $pi -lt $pages.Count; $pi++) {
  $p = $pages[$pi]
  $body = ''
  $toc = $null
  $footSrc = ''
  if ($p.hand) {
    $fragMap = @{ home = $frag_home; cli = $frag_cli; samples = $frag_samples; testing = $frag_testing; 'getting-started' = $frag_getting_started }
    $body = $fragMap[$p.hand]
    if (-not $body) { $body = "<p>Missing embedded page: $($p.hand)</p>" }
    # handcrafted pages still get an "On this page" TOC and search headings
    $toc = New-Object System.Collections.ArrayList
    $headingMatches = [regex]::Matches($body, '<h([23])\s+[^>]*id="([^"]+)"[^>]*>(.*?)</h[23]>')
    foreach ($hm in $headingMatches) {
      $lvl = [int]$hm.Groups[1].Value
      $hid = $hm.Groups[2].Value
      $ht = ($hm.Groups[3].Value -replace '<[^>]+>', '').Trim()
      $ht = [System.Net.WebUtility]::HtmlDecode($ht)
      [void]$toc.Add(@{ id = $hid; text = $ht; level = $lvl })
    }
    $footSrc = "Handcrafted page (embedded in <code>build_docs.ps1</code>)"
  } else {
    $mdPath = Join-Path $root $p.src
    $mdText = Get-Content $mdPath -Raw -Encoding UTF8
    $r = Convert-Md $mdText
    $body = $r.html
    $toc = $r.toc
    $footSrc = "Generated from <code>$($p.src)</code>"
    if ($p.extra) {
      $extraPath = Join-Path $root $p.extra
      if (Test-Path $extraPath) {
        $r2 = Convert-Md (Get-Content $extraPath -Raw -Encoding UTF8)
        $body += "<hr>`n" + $r2.html
        foreach ($t in $r2.toc) { [void]$toc.Add($t) }
      }
    }
  }

  $html = Render-Shell $p $body $toc (Render-PrevNext $pi) $footSrc
  $outPath = Join-Path $site "$($p.slug).html"
  [System.IO.File]::WriteAllText($outPath, $html, $utf8NoBom)

  $hs = New-Object System.Collections.ArrayList
  foreach ($t in $toc) { [void]$hs.Add(@($t.id, $t.text, $t.level)) }
  [void]$searchModel.Add(@{ u = "$($p.slug).html"; t = $p.title; h = $hs })
  Write-Host ("  built {0,-22} {1,7:N0} bytes" -f "$($p.slug).html", (Get-Item $outPath).Length)
}

# 404: GitHub Pages serves this for unknown routes
$nf = @{ slug = '404'; title = 'Page not found'; group = 'Home' }
$nfBody = "<h1>Page not found</h1>`n<p>That page does not exist.`n<a href=`"index.html`">Back to the home page</a>.</p>"
[System.IO.File]::WriteAllText((Join-Path $site '404.html'), (Render-Shell $nf $nfBody $null '' 'Static 404 page'), $utf8NoBom)
Write-Host ("  built {0,-22} {1,7:N0} bytes" -f '404.html', (Get-Item (Join-Path $site '404.html')).Length)

# generated web assets live in docs/assets/ (keeps the Pages root to HTML)
$assets = Join-Path $site 'assets'
if (-not (Test-Path $assets)) { New-Item -ItemType Directory -Path $assets | Out-Null }
[System.IO.File]::WriteAllText((Join-Path $assets 'style.css'), $styleCss, $utf8NoBom)
[System.IO.File]::WriteAllText((Join-Path $assets 'app.js'), $appJs, $utf8NoBom)
$searchJson = ConvertTo-Json -InputObject $searchModel -Depth 6 -Compress
[System.IO.File]::WriteAllText((Join-Path $assets 'search.js'), "window.ALPHA_SEARCH = $searchJson;`n", $utf8NoBom)
Write-Host ("  built {0,-22} {1,7:N0} bytes" -f 'assets/style.css', (Get-Item (Join-Path $assets 'style.css')).Length)
Write-Host ("  built {0,-22} {1,7:N0} bytes" -f 'assets/app.js', (Get-Item (Join-Path $assets 'app.js')).Length)
Write-Host ("  built {0,-22} {1,7:N0} bytes" -f 'assets/search.js', (Get-Item (Join-Path $assets 'search.js')).Length)

Write-Host ""
Write-Host "Docs site built: $site  (Alpha $VERSION, $($pages.Count) pages + 404)"
Write-Host "Open: $(Join-Path $site 'index.html')"
