-- Pandoc Lua filter of the Integra OBC user manual (docs/manual).
--
-- Metadata it reads:
--   manual-mode  html  one chapter as one page of the HTML manual
--                index the contents page (index.html) from docs/manual/index.md
--                pdf   all chapters in one document (tools/manual/build-pdf.sh)
--   manual-dir   the folder of chapters.txt and the chapters (docs/manual)
--   version      the version printed on the contents page
--
-- Rules it enforces (the build fails otherwise):
--   * every explicit id ({#id}) is unique across all chapters: the programs open the
--     manual at these ids (src/help/HelpIds.h);
--   * every link to #id names an id of some chapter.
-- In the HTML pages, a link to an id of another chapter becomes chapter.html#id, a heading
-- without an explicit id gets "<chapter>--<automatic id>" (unique across the pages), and
-- each page gets navigation links and a list of its sections.

local stringify = pandoc.utils.stringify

local function meta_string(meta, key)
  local v = meta[key]
  if v == nil then return nil end
  return stringify(v)
end

local function read_file(path)
  local f = io.open(path, 'r')
  if not f then return nil end
  local s = f:read('a')
  f:close()
  return s
end

local function basename(path)
  return (path:gsub('^.*[/\\]', ''))
end

local function stem(name)
  return (name:gsub('%.md$', ''))
end

-- Every element with an identifier, as (id, element tag).
local function collect_ids(doc)
  local ids = {}
  local function add(el)
    if el.identifier and el.identifier ~= '' then
      table.insert(ids, el.identifier)
    end
  end
  doc:walk({
    Header = add, Div = add, Span = add, CodeBlock = add, Image = add,
    Link = add, Table = add, Figure = add, Code = add,
  })
  return ids
end

local manual = nil -- loaded once per run

local function load_manual(dir)
  local list = read_file(dir .. '/chapters.txt')
  if not list then
    error('manual.lua: no chapters.txt in ' .. dir)
  end
  local m = { dir = dir, chapters = {}, explicit = {}, auto = {} }
  for line in list:gmatch('[^\n]+') do
    local name = line:gsub('^%s+', ''):gsub('%s+$', '')
    if name ~= '' and not name:match('^#') then
      table.insert(m.chapters, name)
    end
  end
  for i, md in ipairs(m.chapters) do
    local text = read_file(dir .. '/' .. md)
    if not text then error('manual.lua: chapter ' .. md .. ' of chapters.txt is missing') end
    local html = stem(md) .. '.html'
    -- Explicit ids: read without automatic identifiers.
    local plain = pandoc.read(text, 'markdown-auto_identifiers')
    local mine = {}
    for _, id in ipairs(collect_ids(plain)) do
      if m.explicit[id] and m.explicit[id] ~= html then
        error('manual.lua: the id "' .. id .. '" is in ' .. m.explicit[id] .. ' and in ' .. html)
      end
      m.explicit[id] = html
      mine[id] = true
    end
    -- Automatic heading ids of this chapter (those that are not explicit).
    local auto = {}
    local full = pandoc.read(text, 'markdown')
    local title = nil
    full:walk({
      Header = function(h)
        if h.level == 1 and not title then title = stringify(h.content) end
        if h.identifier ~= '' and not mine[h.identifier] then auto[h.identifier] = true end
      end,
    })
    m.auto[html] = auto
    m.chapters[i] = { md = md, html = html, stem = stem(md), title = title or stem(md) }
  end
  return m
end

local function chapter_index(m, html)
  for i, c in ipairs(m.chapters) do
    if c.html == html then return i end
  end
  return nil
end

local function html_escape(s)
  return (s:gsub('&', '&amp;'):gsub('<', '&lt;'):gsub('>', '&gt;'))
end

local function nav_block(m, i, class)
  local parts = { '<nav class="manual-nav ' .. class .. '"><a href="index.html">Contents</a>' }
  if i and i > 1 then
    local p = m.chapters[i - 1]
    table.insert(parts, ' | <a href="' .. p.html .. '">&larr; ' .. html_escape(p.title) .. '</a>')
  end
  if i and i < #m.chapters then
    local n = m.chapters[i + 1]
    table.insert(parts, ' | <a href="' .. n.html .. '">' .. html_escape(n.title) .. ' &rarr;</a>')
  end
  table.insert(parts, '</nav>')
  return pandoc.RawBlock('html', table.concat(parts))
end

function Pandoc(doc)
  local mode = meta_string(doc.meta, 'manual-mode') or 'html'
  local dir = meta_string(doc.meta, 'manual-dir')
  if not dir then error('manual.lua: manual-dir is not set') end
  manual = manual or load_manual(dir)
  local m = manual

  if mode == 'pdf' then
    -- One document: check the links, leave everything else to LaTeX.
    local known = {}
    for id, _ in pairs(m.explicit) do known[id] = true end
    doc:walk({ Header = function(h) known[h.identifier] = true end })
    doc:walk({
      Link = function(l)
        local id = l.target:match('^#(.+)$')
        if id and not known[id] then error('manual.lua: link to an unknown id #' .. id) end
      end,
    })
    return doc
  end

  local current = 'index.html'
  if mode == 'html' then
    current = stem(basename(PANDOC_STATE.input_files[1])) .. '.html'
  end
  local this = chapter_index(m, current)
  local auto_here = m.auto[current] or {}

  local function renamed(id)
    if mode == 'html' and auto_here[id] then
      return this and (m.chapters[this].stem .. '--' .. id) or id
    end
    return id
  end

  local function rewrite_link(target)
    local file, id = target:match('^([^#]*)#(.+)$')
    if not id then return target end
    if file ~= '' then return target end
    if m.explicit[id] then
      if m.explicit[id] == current then return '#' .. id end
      return m.explicit[id] .. '#' .. id
    end
    if auto_here[id] then return '#' .. renamed(id) end
    error('manual.lua: ' .. current .. ' links to an unknown id #' .. id)
  end

  doc = doc:walk({
    Header = function(h)
      h.identifier = renamed(h.identifier)
      return h
    end,
    Link = function(l)
      l.target = rewrite_link(l.target)
      return l
    end,
  })

  if mode == 'index' then
    local version = meta_string(doc.meta, 'version')
    local blocks = {}
    for _, b in ipairs(doc.blocks) do table.insert(blocks, b) end
    if version then
      table.insert(blocks, 2, pandoc.Para({ pandoc.Str('Version ' .. version) }))
    end
    -- The contents: every chapter with its level-2 sections.
    local items = {}
    for i, c in ipairs(m.chapters) do
      local text = read_file(dir .. '/' .. c.md)
      local d = pandoc.read(text, 'markdown')
      local subs = {}
      d:walk({
        Header = function(h)
          if h.level == 2 then
            local id = h.identifier
            if m.auto[c.html][id] then id = c.stem .. '--' .. id end
            table.insert(subs, pandoc.Plain({ pandoc.Link(h.content, c.html .. '#' .. id) }))
          end
        end,
      })
      local entry = { pandoc.Plain({ pandoc.Link({ pandoc.Str(i .. '. '), table.unpack(pandoc.Inlines(c.title)) }, c.html, '', { class = 'toc-chapter' }) }) }
      if #subs > 0 then
        local sublist = {}
        for _, s in ipairs(subs) do table.insert(sublist, { s }) end
        table.insert(entry, pandoc.BulletList(sublist))
      end
      table.insert(items, entry)
    end
    table.insert(blocks, pandoc.BulletList(items))
    doc.blocks = blocks
    doc.meta.pagetitle = 'Contents'
    return doc
  end

  -- A chapter page: its title, the navigation, the list of its sections.
  local title = nil
  local sections = {}
  for _, b in ipairs(doc.blocks) do
    if b.t == 'Header' then
      if b.level == 1 and not title then title = stringify(b.content) end
      if b.level == 2 then
        table.insert(sections, { pandoc.Plain({ pandoc.Link(b.content, '#' .. b.identifier) }) })
      end
    end
  end
  doc.meta.pagetitle = title or m.chapters[this].title
  local blocks = { nav_block(m, this, 'top') }
  local placed = false
  for _, b in ipairs(doc.blocks) do
    table.insert(blocks, b)
    if not placed and b.t == 'Header' and b.level == 1 then
      placed = true
      if #sections > 1 then
        table.insert(blocks, pandoc.Div({ pandoc.Para({ pandoc.Strong({ pandoc.Str('In this chapter') }) }), pandoc.BulletList(sections) },
          { class = 'chapter-toc' }))
      end
    end
  end
  table.insert(blocks, nav_block(m, this, 'bottom'))
  doc.blocks = blocks
  return doc
end
