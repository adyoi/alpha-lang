#Requires -Version 5.1
<#
.SYNOPSIS
  GitBook-style static documentation generator for Alpha.

.DESCRIPTION
  Renders every project markdown doc (README, LANGUAGE, BUILTINS,
  LIBRARIES, COMPILER_VM_ROADMAP, AUDIT, ASSUMPTIONS, CHANGELOG) plus
  three handcrafted pages (Home, CLI Reference, Testing) into docs/.
  GitHub Pages serves docs/ directly, so index.html lands at the docs
  root, not a nested site/ folder.

  The output is a zero-dependency static site:
    * sidebar navigation (grouped lists) + per-page "On this page" TOC
    * client-side search over pages and headings (search.js)
    * dark/light theme toggle (persisted, honours prefers-color-scheme)
    * prev/next paging, mobile drawer, scrollspy, skip link

  Regenerate with:
    powershell -ExecutionPolicy Bypass -File docs\build_docs.ps1

  Open docs/index.html. Generated files (docs/*.html, style.css,
  app.js, search.js) are committed so Pages serves them as-is.
#>
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$site = $PSScriptRoot

# version: single source of truth is src/version.h
$VERSION = '0.0.0'
$vh = Get-Content (Join-Path $root 'src\version.h') -Raw
if ($vh -match 'ALPHA_VERSION\s+"([^"]+)"') { $VERSION = $Matches[1] }

# page table: slug, title, sidebar group, source markdown (or hand fragment)
$pages = @(
  @{ slug = 'index';           title = 'Home';              group = 'Home';     src = $null; hand = 'home' },
  @{ slug = 'getting-started'; title = 'Getting Started';   group = 'Start';    src = 'README.md'; hand = $null },
  @{ slug = 'cli';             title = 'CLI Reference';     group = 'Start';    src = $null; hand = 'cli' },
  @{ slug = 'samples';         title = 'Samples';           group = 'Start';    src = $null; hand = 'samples' },
  @{ slug = 'language';        title = 'Language Reference'; group = 'Language'; src = 'docs\LANGUAGE.md'; hand = $null },
  @{ slug = 'builtins';        title = 'Builtins';          group = 'Language'; src = 'docs\BUILTINS.md'; hand = $null },
  @{ slug = 'libraries';       title = 'Libraries';         group = 'Language'; src = 'docs\LIBRARIES.md'; extra = 'libs\README.md'; hand = $null },
  @{ slug = 'roadmap';         title = 'Roadmap';           group = 'Project';  src = 'docs\COMPILER_VM_ROADMAP.md'; hand = $null },
  @{ slug = 'testing';         title = 'Testing';           group = 'Project';  src = $null; hand = 'testing' },
  @{ slug = 'audit';           title = 'Audit';             group = 'Project';  src = 'docs\AUDIT.md'; hand = $null },
  @{ slug = 'assumptions';     title = 'Assumptions';       group = 'Project';  src = 'docs\ASSUMPTIONS.md'; hand = $null },
  @{ slug = 'changelog';       title = 'Changelog';         group = 'Project';  src = 'docs\CHANGELOG.md'; hand = $null }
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
      $cls = ''
      if ($lang) { $cls = ' class="lang-' + ($lang -replace '[^a-zA-Z0-9_-]', '') + '"' }
      $esc = $code.ToString().Replace('&', '&amp;').Replace('<', '&lt;').Replace('>', '&gt;')
      [void]$html.Append('<pre class="code"><code').Append($cls).Append('>').Append($esc).Append("</code></pre>`n")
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
<title>__TITLE__ · Alpha __VERSION__</title>
<meta name="description" content="__DESC__">
<meta name="color-scheme" content="dark light">
<script>(function(){try{var t=localStorage.getItem('alpha-theme');if(!t){t=(window.matchMedia&&window.matchMedia('(prefers-color-scheme: light)').matches)?'light':'dark';}document.documentElement.setAttribute('data-theme',t);}catch(e){document.documentElement.setAttribute('data-theme','dark');}})();</script>
<link rel="stylesheet" href="assets/style.css">
<link rel="icon" href="data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'><rect width='64' height='64' rx='14' fill='%235c9dff'/><text x='32' y='43' text-anchor='middle' font-family='sans-serif' font-size='42' font-weight='700' fill='white'>%CE%B1</text></svg>">
</head>
<body>
<a class="skip-link" href="#main">Skip to content</a>
<header class="topbar">
  <button type="button" class="icon-btn menu-btn" aria-label="Open navigation" aria-expanded="false" aria-controls="sidebar"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M3 6h18M3 12h18M3 18h18"/></svg></button>
  <a class="brand" href="index.html"><span class="logo" aria-hidden="true">&alpha;</span><span class="brand-name">Alpha</span><span class="ver">__VERSION__</span></a>
  <span class="spacer"></span>
  <button type="button" id="theme-toggle" class="icon-btn" aria-label="Switch to light theme"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="12" cy="12" r="4.2"/><path d="M12 1.5v2.6M12 19.9v2.6M1.5 12h2.6M19.9 12h2.6M4.6 4.6l1.8 1.8M17.6 17.6l1.8 1.8M19.4 4.6l-1.8 1.8M6.4 17.6l-1.8 1.8"/></svg></button>
</header>
<div class="layout">
  <nav class="sidebar" id="sidebar" aria-label="Documentation">
    <div class="search">
      <label class="sr-only" for="search-box">Search the docs</label>
      <input id="search-box" type="search" placeholder="Search docs" autocomplete="off">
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
      <p>__FOOTSRC__</p>
      <p>Generated by <code>docs/build_docs.ps1</code> · Alpha __VERSION__</p>
    </footer>
  </main>
</div>
<script src="assets/search.js"></script>
<script src="assets/app.js"></script>
</body>
</html>
'@

$styleCss = @'
/* Alpha docs. Dark default: this is a developer tool, dark is the
 * native register. Light is a real, fully-styled alternate (R-21).
 * Palette: neutral base + one blue accent (R-29). */
:root, [data-theme="dark"] {
  --bg: #0a0a0a; --bg2: #151515; --bg3: #1f1f1f;
  --fg: #fafafa; --fg2: #b4b4b4; --fg3: #8a8a8a;
  --border: #2b2b2b; --accent: #5c9dff; --accent2: #8ab4ff;
  --code-bg: #151515; --code-fg: #fafafa;
  --shadow: rgba(0,0,0,.55);
}
[data-theme="light"] {
  --bg: #ffffff; --bg2: #f5f5f5; --bg3: #ececec;
  --fg: #0a0a0a; --fg2: #525252; --fg3: #6b6b6b;
  --border: #d6d6d6; --accent: #0b63ce; --accent2: #08499e;
  --code-bg: #f5f5f5; --code-fg: #0a0a0a;
  --shadow: rgba(0,0,0,.10);
}
* { box-sizing: border-box; }
html { scroll-behavior: smooth; }
[id] { scroll-margin-top: 72px; }
body {
  margin: 0; background: var(--bg); color: var(--fg);
  font: 16px/1.65 -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif;
  -webkit-font-smoothing: antialiased;
}
/* affordance: every control reads as clickable (R-39) */
a[href], button, summary, label[for] { cursor: pointer; }
button:disabled, [aria-disabled="true"] { cursor: not-allowed; }
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
::selection { background: var(--accent); color: #fff; }

/* focus: visible ring in both themes, never removed (R-32) */
a:focus-visible, button:focus-visible, input:focus-visible, [tabindex]:focus-visible {
  outline: 2px solid var(--accent); outline-offset: 2px; border-radius: 4px;
}

.sr-only {
  position: absolute; width: 1px; height: 1px; padding: 0; margin: -1px;
  overflow: hidden; clip: rect(0 0 0 0); white-space: nowrap; border: 0;
}
.skip-link {
  position: absolute; left: -9999px; top: 0; z-index: 100;
  background: var(--accent); color: #fff; padding: 12px 18px;
  border-radius: 0 0 8px 0; font-weight: 600;
}
.skip-link:focus { left: 0; text-decoration: none; }

/* topbar */
.topbar {
  position: sticky; top: 0; z-index: 40;
  display: flex; align-items: center; gap: 10px;
  height: 56px; padding: 0 14px;
  background: var(--bg2); border-bottom: 1px solid var(--border);
}
.brand { display: flex; align-items: center; gap: 8px; font-weight: 700; color: var(--fg); font-size: 17px; }
.brand:hover { text-decoration: none; }
.logo {
  display: inline-flex; align-items: center; justify-content: center;
  width: 30px; height: 30px; border-radius: 8px; line-height: 1;
  padding-bottom: 0.3em; /* alpha ink sits ~0.15em below box centre; nudge up */
  background: var(--accent); color: #fff; font-size: 18px; font-weight: 700;
}
.ver { font-size: 11px; font-weight: 600; color: var(--fg2); background: var(--bg3); border: 1px solid var(--border); border-radius: 999px; padding: 1px 8px; }
.spacer { flex: 1; }
.icon-btn {
  display: inline-flex; align-items: center; justify-content: center;
  background: transparent; border: 1px solid var(--border); color: var(--fg);
  border-radius: 9px; width: 44px; height: 44px; font-size: 17px;
}
.icon-btn:hover { background: var(--bg3); }
.icon-btn:active { background: var(--border); }
.icon-btn svg { width: 20px; height: 20px; display: block; }
.menu-btn { display: none; }

/* layout */
.layout { display: flex; min-height: calc(100vh - 56px); }
.sidebar {
  width: 288px; flex: 0 0 288px;
  background: var(--bg2); border-right: 1px solid var(--border);
  padding: 14px 12px 40px; position: sticky; top: 56px;
  height: calc(100vh - 56px); overflow-y: auto;
}
/* sidebar scrollbar: thin, transparent rail, subtle rounded thumb */
.sidebar { scrollbar-width: thin; scrollbar-color: var(--fg3) transparent; }
.sidebar::-webkit-scrollbar { width: 10px; }
.sidebar::-webkit-scrollbar-track { background: transparent; }
.sidebar::-webkit-scrollbar-thumb { background: var(--fg3); border-radius: 999px; border: 3px solid var(--bg2); }
.sidebar::-webkit-scrollbar-thumb:hover { background: var(--fg2); }
.content { flex: 1; min-width: 0; padding: 28px 40px 60px; }
.doc { max-width: 860px; margin: 0 auto; }

/* search */
.search { position: relative; margin-bottom: 14px; }
.search input {
  width: 100%; padding: 11px 12px; border-radius: 9px;
  border: 1px solid var(--border); background: var(--bg); color: var(--fg);
  font-size: 14px; outline: none;
}
.search input:focus { border-color: var(--accent); }
.search-results { margin-top: 6px; display: flex; flex-direction: column; gap: 2px; }
.search-results:empty { display: none; }
.search-hit { font-size: 13px; padding: 9px 10px; border-radius: 7px; color: var(--fg2); }
.search-hit:hover { background: var(--bg3); color: var(--fg); text-decoration: none; }
.search-hit.none { color: var(--fg3); font-style: italic; }

/* sidebar navigation: grouped lists (R-24, R-39) */
.nav-list { list-style: none; margin: 0; padding: 0; }
.nav-group { margin-bottom: 12px; }
.nav-head {
  font-size: 11px; font-weight: 700; letter-spacing: .07em; text-transform: uppercase;
  color: var(--fg3); margin: 0; padding: 6px 10px 4px;
}
.nav-items { list-style: none; margin: 0; padding: 0; }
a.nav-link {
  display: block; padding: 10px 12px; border-radius: 8px;   /* 44px target (R-03) */
  color: var(--fg2); font-size: 14.5px; border-left: 2px solid transparent;
}
a.nav-link:hover { background: var(--bg3); color: var(--fg); text-decoration: none; }
a.nav-link.active, a.nav-link[aria-current="page"] {
  color: var(--accent); background: var(--bg3); border-left-color: var(--accent); font-weight: 600;
}

/* in-page TOC */
.toc { margin-top: 16px; border-top: 1px solid var(--border); padding-top: 8px; }
.toc ul { list-style: none; margin: 0; padding: 0; }
.toc a { display: block; font-size: 13px; color: var(--fg3); padding: 7px 10px; border-radius: 6px; }
.toc a.lv3 { padding-left: 24px; }
.toc a:hover { color: var(--fg); text-decoration: none; }
.toc a.active { color: var(--accent); font-weight: 600; }

/* typography */
.doc h1 { font-size: 2em; line-height: 1.25; margin: .2em 0 .6em; padding-bottom: .3em; border-bottom: 1px solid var(--border); }
.doc h2 { font-size: 1.5em; margin: 1.6em 0 .6em; padding-bottom: .3em; border-bottom: 1px solid var(--border); }
.doc h3 { font-size: 1.2em; margin: 1.4em 0 .5em; }
.doc h4 { font-size: 1.05em; margin: 1.2em 0 .4em; color: var(--fg2); }
.doc p { margin: .8em 0; }
.doc ul, .doc ol { padding-left: 1.6em; margin: .8em 0; }
.doc li { margin: .3em 0; }
.doc li > ul, .doc li > ol { margin: .2em 0; }
.doc hr { border: none; border-top: 1px solid var(--border); margin: 2em 0; }
.doc strong { color: var(--fg); }
.doc blockquote {
  margin: 1em 0; padding: .6em 1em; color: var(--fg2);
  border-left: 3px solid var(--accent); background: var(--bg2); border-radius: 0 8px 8px 0;
}
.doc blockquote p { margin: .3em 0; }

/* code */
.doc code {
  background: var(--code-bg); border: 1px solid var(--border);
  padding: .1em .4em; border-radius: 6px; font-size: .88em; color: var(--code-fg);
  font-family: ui-monospace, SFMono-Regular, "Cascadia Code", Consolas, "Liberation Mono", monospace;
}
.doc pre.code {
  background: var(--code-bg); border: 1px solid var(--border); border-radius: 10px;
  padding: 14px 16px; overflow-x: auto; margin: 1em 0; line-height: 1.5;
}
.doc pre.code code { background: transparent; border: none; padding: 0; font-size: .86em; }

/* tables */
.doc table { border-collapse: collapse; width: 100%; margin: 1.2em 0; font-size: .92em; display: block; overflow-x: auto; }
.doc th, .doc td { border: 1px solid var(--border); padding: 7px 11px; text-align: left; vertical-align: top; }
.doc th { background: var(--bg2); font-weight: 700; }

/* prev/next + footer */
.prevnext { display: flex; gap: 12px; max-width: 860px; margin: 48px auto 0; }
.prevnext a {
  flex: 1; border: 1px solid var(--border); border-radius: 10px; padding: 12px 16px;
  background: var(--bg2); color: var(--fg2); font-size: 14px;
}
.prevnext a:hover { border-color: var(--accent); color: var(--fg); text-decoration: none; }
.prevnext .pn-label { display: block; font-size: 11px; text-transform: uppercase; letter-spacing: .06em; color: var(--fg3); margin-bottom: 3px; }
.prevnext .next { text-align: right; }
.pagefoot {
  max-width: 860px; margin: 36px auto 0; padding-top: 14px; border-top: 1px solid var(--border);
  display: flex; justify-content: space-between; gap: 12px; flex-wrap: wrap;
  color: var(--fg3); font-size: 12.5px;
}
.pagefoot p { margin: 0; }

/* home page */
.hero { text-align: center; padding: 40px 0 24px; }
.hero .big-logo {
  display: inline-flex; align-items: center; justify-content: center;
  width: 76px; height: 76px; border-radius: 20px; background: var(--accent);
  color: #fff; font-size: 46px; font-weight: 700; margin-bottom: 18px;
  line-height: 1; padding-bottom: 0.3em;
}
.hero h1 { border: none; margin: 0 0 8px; font-size: 2.4em; }
.hero .tagline { color: var(--fg2); font-size: 1.15em; max-width: 640px; margin: 0 auto 18px; }
.badges { display: flex; gap: 8px; justify-content: center; flex-wrap: wrap; margin-bottom: 8px; }
.badge {
  font-size: 12px; font-weight: 600; color: var(--fg2);
  background: var(--bg2); border: 1px solid var(--border); border-radius: 999px; padding: 4px 12px;
}
/* two primary entry points, visually heavier than the reference lists */
.cards-2 { display: grid; grid-template-columns: repeat(auto-fit, minmax(260px, 1fr)); gap: 14px; margin: 1em 0 1.4em; }
.card-lead { background: var(--bg2); border: 1px solid var(--border); border-radius: 12px; padding: 20px 22px; }
.card-lead h3 { margin: 0 0 6px; font-size: 1.15em; }
.card-lead p { margin: 0 0 12px; color: var(--fg2); font-size: .95em; }
.card-lead .go { font-weight: 600; }
/* compact reference lists: flat, separated by rules, no boxes */
.ref-list { list-style: none; margin: .6em 0 1.4em; padding: 0; }
.ref-list li { border-top: 1px solid var(--border); padding: 12px 2px; }
.ref-list li:first-child { border-top: none; }
.ref-list .ref-name { font-weight: 600; }
.ref-list .ref-desc { display: block; color: var(--fg2); font-size: .92em; margin-top: 2px; }
.section-head { font-size: 1.35em; margin: 1.8em 0 .4em; }

/* mobile: a real reflow, drawer + scrim (R-03) */
.scrim { display: none; }
@media (max-width: 900px) {
  .menu-btn { display: inline-flex; }
  .sidebar {
    position: fixed; left: 0; top: 56px; bottom: 0; z-index: 30;
    transform: translateX(-105%); transition: transform .18s ease;
    box-shadow: 4px 0 18px var(--shadow);
  }
  body.nav-open .sidebar { transform: none; }
  .scrim { display: block; position: fixed; inset: 56px 0 0 0; background: rgba(0,0,0,.4); opacity: 0; pointer-events: none; transition: opacity .18s; z-index: 20; }
  body.nav-open .scrim { opacity: 1; pointer-events: auto; }
  .content { padding: 20px 18px 48px; }
}

/* motion: hover/focus/drawer only; respect the user setting (R-39) */
@media (prefers-reduced-motion: reduce) {
  html { scroll-behavior: auto; }
  .sidebar, .scrim { transition: none; }
}
@media print { .topbar, .sidebar, .prevnext, .pagefoot, .skip-link { display: none; } }
'@

$appJs = @'
(function () {
  var root = document.documentElement;
  var btn = document.getElementById('theme-toggle');
  var menu = document.querySelector('.menu-btn');
  var scrim = document.getElementById('scrim');

  var SUN = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="12" cy="12" r="4.2"/><path d="M12 1.5v2.6M12 19.9v2.6M1.5 12h2.6M19.9 12h2.6M4.6 4.6l1.8 1.8M17.6 17.6l1.8 1.8M19.4 4.6l-1.8 1.8M6.4 17.6l-1.8 1.8"/></svg>';
  var MOON = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M20.5 14.3A8.5 8.5 0 1 1 9.7 3.5a6.8 6.8 0 0 0 10.8 10.8z"/></svg>';
  function current() { return root.getAttribute('data-theme') === 'light' ? 'light' : 'dark'; }
  function apply(t) {
    root.setAttribute('data-theme', t);
    try { localStorage.setItem('alpha-theme', t); } catch (e) {}
    if (btn) {
      btn.innerHTML = (t === 'dark' ? SUN : MOON);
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
  $out = $out.Replace('__DESC__', "$($page.title) · Alpha language docs (v$VERSION)")
  $out = $out.Replace('__VERSION__', $VERSION)
  $out = $out.Replace('__NAV__', (Build-Nav $page.slug))
  $out = $out.Replace('__TOC__', (Build-Toc $toc))
  $out = $out.Replace('__BODY__', $bodyHtml)
  $out = $out.Replace('__PREVNEXT__', $prevNextHtml)
  $out = $out.Replace('__FOOTSRC__', $footSrc)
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
for ($pi = 0; $pi -lt $pages.Count; $pi++) {
  $p = $pages[$pi]
  $body = ''
  $toc = $null
  $footSrc = ''
  if ($p.hand) {
    $fragPath = Join-Path $PSScriptRoot ("pages\" + $p.hand + ".frag.html")
    if (Test-Path $fragPath) { $body = Get-Content $fragPath -Raw -Encoding UTF8 }
    else { $body = "<p>Missing fragment: pages/$($p.hand).frag.html</p>" }
    # handcrafted pages still get an "On this page" TOC and search headings
    $toc = New-Object System.Collections.ArrayList
    foreach ($m in [regex]::Matches($body, '<h([23])[^>]*id="([^"]+)"[^>]*>(.*?)</h\1>')) {
      $plain = ($m.Groups[3].Value -replace '<[^>]+>', '').Trim()
      [void]$toc.Add(@{ id = $m.Groups[2].Value; text = $plain; level = [int]$m.Groups[1].Value })
    }
    $footSrc = "Handcrafted page (<code>docs/pages/$($p.hand).frag.html</>)"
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