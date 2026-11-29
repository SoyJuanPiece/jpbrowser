// layout.cpp — construcción de cajas + layout block/inline/flex/abs desde cero
#include "layout.hpp"
#include "util.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>

namespace jp {

// ======================== UA stylesheet ========================
static const char* UA_CSS = R"CSS(
html, body, div, p, h1, h2, h3, h4, h5, h6, ul, ol, li, dl, dt, dd,
section, article, header, footer, nav, main, aside, form, fieldset,
figure, figcaption, blockquote, pre, hr, table, tr, td, th, thead, tbody,
address, center, dir, menu, legend, details, summary, dialog {
  display: block;
}
head, title, meta, link, base, style, script, noscript { display: none; }
span, a, em, strong, b, i, u, s, small, big, sub, sup, code, kbd, samp, var,
abbr, cite, q, dfn, mark, time, ins, del, label, select, textarea, button,
output, ruby, rt, rp, bdi, bdo, wbr, picture, slot, content {
  display: inline;
}
img, svg, video, canvas, embed, object, iframe, input, progress, meter {
  display: inline-block;
}
ul, ol { margin-top: 1em; margin-bottom: 1em; padding-left: 40px; }
ul { list-style-type: disc; }
ol { list-style-type: decimal; }
li { display: list-item; }
p { margin-top: 1em; margin-bottom: 1em; }
h1 { font-size: 2em; font-weight: bold; margin-top: 0.67em; margin-bottom: 0.67em; }
h2 { font-size: 1.5em; font-weight: bold; margin-top: 0.83em; margin-bottom: 0.83em; }
h3 { font-size: 1.17em; font-weight: bold; margin-top: 1em; margin-bottom: 1em; }
h4 { font-size: 1em; font-weight: bold; margin-top: 1.33em; margin-bottom: 1.33em; }
h5 { font-size: 0.83em; font-weight: bold; margin-top: 1.67em; margin-bottom: 1.67em; }
h6 { font-size: 0.67em; font-weight: bold; margin-top: 2.33em; margin-bottom: 2.33em; }
blockquote { margin-top: 1em; margin-bottom: 1em; margin-left: 40px; margin-right: 40px; }
pre { font-family: monospace; white-space: pre; margin-top: 1em; margin-bottom: 1em; }
code, kbd, samp { font-family: monospace; }
b, strong { font-weight: bold; }
i, em, cite, var { font-style: italic; }
u, ins { text-decoration: underline; }
s, strike, del { text-decoration: line-through; }
small { font-size: 0.83em; }
big { font-size: 1.17em; }
sub { font-size: 0.83em; }
sup { font-size: 0.83em; }
a { color: #0000EE; text-decoration: underline; }
a:visited { color: #551A8B; }
a:hover { text-decoration: underline; }
hr { margin-top: 0.5em; margin-bottom: 0.5em; border-top-width: 1px; border-top-style: solid; border-top-color: #808080; height: 0; }
dl { margin-top: 1em; margin-bottom: 1em; }
dt { font-weight: bold; }
dd { margin-left: 40px; }
table { border-collapse: collapse; }
td, th { padding: 1px; vertical-align: top; }
th { font-weight: bold; text-align: center; }
body { margin: 8px; display: block; }
address { font-style: italic; }
center { text-align: center; }
label { cursor: default; }
button, input, select, textarea {
  font-family: inherit; font-size: inherit;
}
button { padding: 2px 6px; border-top-width: 1px; border-right-width: 1px; border-bottom-width: 1px; border-left-width: 1px; border-top-style: solid; border-right-style: solid; border-bottom-style: solid; border-left-style: solid; border-top-color: #767676; border-right-color: #767676; border-bottom-color: #767676; border-left-color: #767676; background-color: #EFEFEF; display: inline-block; }
input[type=text], input:not([type]), textarea { border-top-width: 1px; border-right-width: 1px; border-bottom-width: 1px; border-left-width: 1px; border-top-style: solid; border-right-style: solid; border-bottom-style: solid; border-left-style: solid; border-top-color: #767676; border-right-color: #767676; border-bottom-color: #767676; border-left-color: #767676; padding: 2px 4px; display: inline-block; background-color: #FFFFFF; }
img { border: 0; }
figure { margin-top: 1em; margin-bottom: 1em; margin-left: 40px; margin-right: 40px; }
)CSS";

// ======================== helpers ========================
static bool is_block_display(Display d){
  return d==Display::Block || d==Display::Flex || d==Display::Table ||
         d==Display::ListItem || d==Display::FlowRoot;
}
static bool is_none(Display d){ return d==Display::None; }

// separa texto por palabras conservando espacios: (palabra, espacio_posterior)
struct WordPiece {
  std::string text;
  bool trailing_space = false;
  bool hard_break = false; // \n con white-space: pre
};

static std::vector<WordPiece> split_words(const std::string& utf8, WhiteSpace ws){
  std::vector<WordPiece> out;
  size_t i = 0;
  bool collapse = (ws==WhiteSpace::Normal || ws==WhiteSpace::PreWrap || ws==WhiteSpace::Nowrap);
  bool pre = (ws==WhiteSpace::Pre || ws==WhiteSpace::PreWrap);
  (void)collapse;
  size_t n = utf8.size();
  while(i < n){
    // decodificar cp
    uint32_t cp; int k = utf8_decode(utf8.data()+i, n-i, cp);
    if(!k){ i++; continue; }
    bool is_space = (cp==' '||cp=='\t');
    bool is_nl = (cp=='\n'||cp=='\r');
    if(is_nl && pre){
      out.push_back({"", false, true});
      i += k;
      continue;
    }
    if(is_nl && !pre){
      // tratar como espacio si white-space normal
      if(ws==WhiteSpace::Normal){
        i += k;
        if(!out.empty()){
          if(!out.back().trailing_space && !out.back().hard_break &&
             !out.back().text.empty() && out.back().text != " ")
            out.back().trailing_space = true;
        } else {
          // newline al inicio del nodo: colapsa a un espacio (ver arriba)
          WordPiece wp; wp.text = " "; wp.trailing_space = false;
          out.push_back(wp);
        }
        continue;
      }
      i += k;
      continue;
    }
    if(is_space){
      if(ws==WhiteSpace::Pre || ws==WhiteSpace::PreWrap || ws==WhiteSpace::Nowrap){
        // espacio literal
        if(!out.empty() && !out.back().trailing_space && !out.back().text.empty())
          out.back().trailing_space = true;
        else {
          WordPiece wp; wp.text = (cp=='\t') ? "    " : " "; wp.trailing_space=false;
          // espacio suelto al inicio de línea se maneja en line-breaking
          out.push_back(wp);
        }
        i += k;
        continue;
      }
      // normal: colapsar — marcar espacio posterior en la palabra anterior.
      // Si out está vacío (inicio de ESTE nodo de texto, no de línea), emitir
      // una pieza de espacio: el line-breaking la descarta al inicio de línea,
      // pero conserva el espacio entre inlines hermanos ("</b> por ...").
      if(!out.empty()){
        if(!out.back().text.empty() && out.back().text != " " && !out.back().trailing_space)
          out.back().trailing_space = true;
        // si back ya es " ": colapsado, no hacer nada
      } else {
        WordPiece wp; wp.text = " "; wp.trailing_space = false;
        out.push_back(wp);
      }
      i += k;
      // consumir más espacios
      while(i<n){
        uint32_t c2; int k2 = utf8_decode(utf8.data()+i, n-i, c2);
        if(!k2) break;
        if(c2==' '||c2=='\t'||c2=='\n'||c2=='\r') i += k2;
        else break;
      }
      continue;
    }
    // palabra
    WordPiece wp;
    while(i < n){
      uint32_t c2; int k2 = utf8_decode(utf8.data()+i, n-i, c2);
      if(!k2){ i++; continue; }
      bool sp = (c2==' '||c2=='\t');
      bool nl = (c2=='\n'||c2=='\r');
      if(nl && (ws==WhiteSpace::Normal)) break;
      if(nl && (ws==WhiteSpace::Pre||ws==WhiteSpace::PreWrap)) break;
      if(sp && (ws==WhiteSpace::Normal)) break;
      wp.text.append(utf8.data()+i, k2);
      i += k2;
    }
    if(!wp.text.empty()) out.push_back(std::move(wp));
  }
  return out;
}

// ======================== builder ========================
namespace {

struct BuildCtx {
  Document* doc;
  const Stylesheet* sheet;
  StyleTree* styles;
  float vw, vh;
  std::vector<ElementRef> sibling_scratch; // no usado directamente

  // mapa Element* → ElementRef enlazado (estable durante build)
  std::unordered_map<const Element*, std::unique_ptr<ElementRef>> refs;
  // vectores de hermanos por padre (estables)
  std::unordered_map<const Node*, std::vector<ElementRef>> sibling_vecs;
  std::vector<std::string> class_cache; // no usado

  const Style* style_of(Element* el, const Style* parent_style, int nth_index, bool is_root,
                        const ElementRef* self_ref, bool link_state){
    ComputedInput in;
    in.sheet = sheet;
    in.inline_style = el->attr("style");
    in.parent_style = parent_style;
    in.tag = el->tag;
    in.id = el->attr("id");
    // classes
    static thread_local std::vector<std::string> tmp_classes;
    tmp_classes.clear();
    {
      std::string cls = el->attr("class");
      size_t i=0;
      while(i<cls.size()){
        while(i<cls.size() && is_ascii_space(cls[i])) i++;
        size_t j=i;
        while(j<cls.size() && !is_ascii_space(cls[j])) j++;
        if(j>i) tmp_classes.push_back(cls.substr(i,j-i));
        i=j;
      }
    }
    in.classes = &tmp_classes;
    in.attributes = &el->attrs;
    in.nth_child_index = nth_index;
    in.is_root = is_root;
    in.viewport_w = vw;
    in.viewport_h = vh;
    in.link = link_state;
    Style s = compute_style(in, const_cast<ElementRef*>(self_ref));
    return styles->allocate(el, std::move(s));
  }
};

LayoutBox* make_box(LayoutBox::Kind k){
  auto b = std::make_unique<LayoutBox>();
  b->kind = k;
  return nullptr; // caller gestiona
}

// construye refs enlazados para todo el árbol de una vez
void build_refs(BuildCtx& ctx, Node* node, ElementRef* parent_ref){
  if(!node) return;
  if(node->type != Node::ElementNode) return;
  Element* el = static_cast<Element*>(node);

  // vector de hermanos elementales de este padre
  std::vector<ElementRef>* sibs = nullptr;
  if(parent_ref){
    // el padre ya tiene su vector en sibling_vecs[?] — lo creamos en el padre antes
  }
  (void)sibs;

  // crear ref para este elemento
  auto ref = std::make_unique<ElementRef>();
  ref->tag = el->tag;
  ref->id = el->attr("id");
  // classes
  // (se rellena con puntero a cache del elemento — usamos atributo directo)
  ref->attributes = &el->attrs;
  ref->parent = parent_ref;
  ref->is_root = (parent_ref == nullptr);
  ElementRef* rp = ref.get();

  // vector de hijos elementales
  auto& child_vec = ctx.sibling_vecs[el];
  child_vec.clear();
  for(auto& c : el->children){
    if(c->type == Node::ElementNode){
      Element* ce = static_cast<Element*>(c.get());
      ElementRef cr;
      cr.tag = ce->tag;
      cr.id = ce->attr("id");
      cr.attributes = &ce->attrs;
      cr.parent = rp;
      cr.index_in_parent = (int)child_vec.size();
      child_vec.push_back(cr);
    }
  }
  rp->siblings = &child_vec;
  // corregir parent de cada hijo en el vector + crear sus refs recursivamente
  int idx = 0;
  for(auto& c : el->children){
    if(c->type != Node::ElementNode) continue;
    Element* ce = static_cast<Element*>(c.get());
    child_vec[idx].index_in_parent = idx;
    // classes del hijo
    // (rellenamos después en fill_ref_classes)
    ctx.refs[ce] = nullptr; // placeholder — lo llenamos abajo
    idx++;
  }

  ctx.refs[el] = std::move(ref);

  // recursión: para cada hijo elemental, su ref ya está en child_vec[idx] pero necesitamos
  // que ctx.refs[ce] apunte a un objeto con siblings correcto. Apuntamos al slot del vector.
  idx = 0;
  for(auto& c : el->children){
    if(c->type != Node::ElementNode) continue;
    Element* ce = static_cast<Element*>(c.get());
    // apuntamos el ref del hijo al slot del vector de hermanos (que ya tiene parent/siblings)
    // pero el vector podría re-allocation al crecer — ya está completo, seguro.
    // Creamos ref del hijo como copia del slot para poder setear classes:
    // Mejor: hacer que ctx.refs[ce] = &child_vec[idx] directamente (sin unique_ptr).
    idx++;
  }
}

} // namespace

// Dado que el manejo de punteros estables es delicado, rehacemos el build con un
// enfoque más simple y robusto: pre-order con vectors en deque (estables).

namespace {

struct ElementRefStore {
  // deque → referencias estables
  std::deque<ElementRef> pool;
  std::unordered_map<const Element*, ElementRef*> by_el;

  ElementRef* make(Element* el, ElementRef* parent, int nth, bool is_root){
    pool.push_back(ElementRef());
    ElementRef* r = &pool.back();
    r->tag = el->tag;
    r->id = el->attr("id");
    r->attributes = &el->attrs;
    r->parent = parent;
    r->index_in_parent = nth;
    r->is_root = is_root;
    by_el[el] = r;
    return r;
  }
};

struct StyleCtx {
  Document* doc;
  const Stylesheet* sheet;
  StyleTree* styles;
  ElementRefStore* refs;
  float vw, vh;
  std::vector<std::string> class_vec; // scratch

  const Style* compute(Element* el, const Style* parent_style, bool link_state){
    ElementRef* self = refs->by_el[el];
    ComputedInput in;
    in.sheet = sheet;
    in.inline_style = el->attr("style");
    in.parent_style = parent_style;
    in.tag = el->tag;
    in.id = el->attr("id");
    // classes
    class_vec.clear();
    std::string cls = el->attr("class");
    size_t i=0;
    while(i<cls.size()){
      while(i<cls.size() && is_ascii_space(cls[i])) i++;
      size_t j=i;
      while(j<cls.size() && !is_ascii_space(cls[j])) j++;
      if(j>i) class_vec.push_back(cls.substr(i,j-i));
      i=j;
    }
    in.classes = &class_vec;
    in.attributes = &el->attrs;
    in.is_root = self && self->is_root;
    in.viewport_w = vw; in.viewport_h = vh;
    in.link = link_state;
    return styles->allocate(el, compute_style(in, self));
  }
};

// ---------- construcción de cajas ----------
struct BoxBuild {
  StyleCtx* sc;
  LayoutBox* parent_box;       // contenedor de cajas (block)
  const Style* parent_style;   // estilo del elemento contenedor
  Element* parent_el;
  std::string inherited_href;

  // construye cajas para los hijos de `el` dentro de `box` (contenedor block)
  void build_children(Element* el, LayoutBox* box, const Style* st, const std::string& href);
  void build_one(Element* child, LayoutBox* box, const Style* parent_style,
                 int nth, bool is_root, const std::string& href, std::vector<ElementRef>* parent_sibs);
};

// estilo limpio para cajas anónimas: sin márgenes/padding/bordes/fondo
static Style make_anon_style(const Style* base){
  Style s;
  if(base) s = *base;
  s.display = Display::Block;
  s.position = Position::Static;
  for(int i=0;i<4;i++){
    s.margin[i] = Length::from_px(0);
    s.padding[i] = Length::from_px(0);
    s.border_width[i] = 0;
    s.border_style[i] = BorderStyle::None;
    s.border_radius[i] = Length::from_px(0);
  }
  s.background_color = Color{0,0,0,0};
  s.background_image.clear();
  s.height = Length::auto_();
  s.width = Length::auto_();
  s.overflow_x = s.overflow_y = Overflow::Visible;
  s.opacity = 1.f;
  return s;
}

// crea caja anónima block si hace falta para agrupar inlines
LayoutBox* ensure_anon(LayoutBox* box){
  if(box->children.empty()){
    auto b = std::make_unique<LayoutBox>();
    b->kind = LayoutBox::Anonymous;
    b->style = box->style;
    LayoutBox* p = b.get();
    box->children.push_back(std::move(b));
    return p;
  }
  auto& last = box->children.back();
  if(last->kind == LayoutBox::Block || last->kind == LayoutBox::Atomic ||
     last->kind == LayoutBox::Anonymous || last->kind == LayoutBox::Line)
    return last.get();
  // último es Text (inline suelto) → agrupar
  auto b = std::make_unique<LayoutBox>();
  b->kind = LayoutBox::Anonymous;
  b->style = box->style;
  // mover todos los Text consecutivos al final
  size_t start = box->children.size();
  while(start>0 && box->children[start-1]->kind == LayoutBox::Text) start--;
  LayoutBox* p = b.get();
  // insertar antes de los textos
  box->children.insert(box->children.begin()+start, std::move(b));
  for(size_t i=start+1;i<box->children.size();i++){
    // nada — los textos quedan después del anónimo... mejor: moverlos dentro
  }
  // mover textos trailing dentro del anónimo
  std::vector<std::unique_ptr<LayoutBox>> trailing;
  while(!box->children.empty() && box->children.back()->kind == LayoutBox::Text && box->children.back().get()!=p){
    // ojo: p ya insertado; los textos que estaban después siguen después
    break;
  }
  // simplificación: mover todos los Text que siguen al anónimo
  {
    std::vector<std::unique_ptr<LayoutBox>> to_move;
    for(size_t i=0;i<box->children.size();){
      if(box->children[i].get()==p){ i++; continue; }
      if(box->children[i]->kind==LayoutBox::Text){
        to_move.push_back(std::move(box->children[i]));
        box->children.erase(box->children.begin()+i);
      } else i++;
    }
    // solo mover los que estaban antes? — mal. Rehacer abajo.
    for(auto& t : to_move) p->children.push_back(std::move(t));
  }
  return p;
}

// Versión limpia: recorremos hijos y agrupamos runs consecutivos de inlines.
void BoxBuild::build_children(Element* el, LayoutBox* box, const Style* st, const std::string& href){
  int nth = 0;
  LayoutBox* anon = nullptr; // contenedor inline actual
  auto flush_anon = [&](){ anon = nullptr; };

  for(auto& child_node : el->children){
    if(child_node->type == Node::TextNode){
      std::string text = child_node->data;
      // quitar nodos de solo whitespace entre bloques se decide al final;
      // por ahora creamos caja Text siempre (layout decide si descartar)
      if(text.find_first_not_of(" \t\n\r\f") == std::string::npos){
        // whitespace puro: crear caja de todas formas si hay contexto inline activo
        if(!anon && !box->children.empty()){
          // si el anterior es block, ignorar whitespace
          auto& prev = box->children.back();
          if(prev->kind==LayoutBox::Block || prev->kind==LayoutBox::Anonymous || prev->kind==LayoutBox::Atomic)
            continue;
        }
        if(box->children.empty() && !anon) continue; // al inicio ignorar
      }
      if(!anon){
        auto b = std::make_unique<LayoutBox>();
        b->kind = LayoutBox::Anonymous;
        b->anon_style = make_anon_style(st);
        b->style = &b->anon_style;
        b->href = href;
        anon = b.get();
        box->children.push_back(std::move(b));
      }
      auto t = std::make_unique<LayoutBox>();
      t->kind = LayoutBox::Text;
      t->el = nullptr;
      t->style = st;
      t->href = href;
      t->run.text = text;
      t->run.style = st;
      t->run.href = href;
      anon->children.push_back(std::move(t));
      continue;
    }
    if(child_node->type != Node::ElementNode) continue;
    Element* child = static_cast<Element*>(child_node.get());

    const Style* cs = sc->compute(child, st, child->tag=="a" && !child->attr("href").empty());
    if(is_none(cs->display)) continue;

    // heredar href
    std::string child_href = href;
    if(child->tag=="a" && !child->attr("href").empty())
      child_href = child->attr("href");
    if(child->tag=="area" && !child->attr("href").empty())
      child_href = child->attr("href");

    bool block_level = is_block_display(cs->display) || cs->position==Position::Absolute ||
                       cs->position==Position::Fixed;

    if(block_level){
      flush_anon();
      nth++;
      auto b = std::make_unique<LayoutBox>();
      b->kind = (cs->display==Display::Flex || cs->display==Display::Table ||
                 cs->display==Display::ListItem) ? LayoutBox::Block : LayoutBox::Block;
      b->el = child;
      b->style = cs;
      b->href = child_href;
      LayoutBox* bp = b.get();
      box->children.push_back(std::move(b));
      // hijos recursivos (o contenido inline → anónimo dentro)
      build_children(child, bp, cs, child_href);
      continue;
    }

    // nivel inline / atomic
    nth++;
    bool atomic = (cs->display==Display::InlineBlock || child->tag=="img" ||
                   cs->display==Display::Flex && false);
    // <br> es inline pero fuerza salto — tratamos como texto especial
    if(child->tag=="br"){
      if(!anon){
        auto b = std::make_unique<LayoutBox>();
        b->kind = LayoutBox::Anonymous;
        b->anon_style = make_anon_style(st);
        b->style = &b->anon_style;
        b->href = href;
        anon = b.get();
        box->children.push_back(std::move(b));
      }
      auto t = std::make_unique<LayoutBox>();
      t->kind = LayoutBox::Text;
      t->style = st;
      t->href = child_href;
      t->el = child;
      t->run.text = "\n";
      t->run.style = st;
      t->el = child;
      anon->children.push_back(std::move(t));
      continue;
    }

    if(child->tag=="img" || cs->display==Display::InlineBlock){
      // atomico
      flush_anon();
      auto b = std::make_unique<LayoutBox>();
      b->kind = LayoutBox::Atomic;
      b->el = child;
      b->style = cs;
      b->href = child_href;
      LayoutBox* bp = b.get();
      box->children.push_back(std::move(b));
      if(child->tag=="img"){
        bp->is_image = true;
        // tamaño intrinsic se resuelve en layout (atributos width/height)
      } else {
        // inline-block con contenido
        build_children(child, bp, cs, child_href);
      }
      continue;
    }

    // inline normal (span, a, em...)
    if(!anon){
      auto b = std::make_unique<LayoutBox>();
      b->kind = LayoutBox::Anonymous;
      b->anon_style = make_anon_style(st);
      b->style = &b->anon_style;
      b->href = href;
      anon = b.get();
      box->children.push_back(std::move(b));
    }
    // construir contenido del inline dentro del anónimo actual:
    // los hijos inline se "aplana" — llamamos build_children con box=anon
    // pero necesitamos conservar estilo del hijo para texto
    // Solución: construir sub-cajas del hijo dentro del anon con su estilo
    build_children(child, anon, cs, child_href);
  }
}

} // namespace (BoxBuild)

// ======================== layout ========================
namespace {

struct LayoutCtx {
  float vw, vh;

  // resuelve margenes/padding/bordes en px
  static float resolve(const Length& l, float ref, float em_base){
    if(l.is_auto) return 0;
    if(l.is_percent) return ref * l.percent / 100.f;
    return l.px;
  }

  // calcula width del box según estilo y disponible
  void calc_box_geometry(LayoutBox* b, float avail_w, float em_base){
    const Style* st = b->style;
    if(!st) return;
    float ml = resolve(st->margin[3], avail_w, em_base);
    float mr = resolve(st->margin[1], avail_w, em_base);
    float pl = resolve(st->padding[3], avail_w, em_base);
    float pr = resolve(st->padding[1], avail_w, em_base);
    float pt = resolve(st->padding[0], avail_w, em_base);
    float pb = resolve(st->padding[2], avail_w, em_base);
    float mt = resolve(st->margin[0], avail_w, em_base);
    float mb = resolve(st->margin[2], avail_w, em_base);

    // bordes: solo sólidos cuentan grosor
    float bl=0,br=0,bt=0,bb=0;
    if(st->border_style[3]!=BorderStyle::None) bl = st->border_width[3];
    if(st->border_style[1]!=BorderStyle::None) br = st->border_width[1];
    if(st->border_style[0]!=BorderStyle::None) bt = st->border_width[0];
    if(st->border_style[2]!=BorderStyle::None) bb = st->border_width[2];

    b->margin_left=ml; b->margin_right=mr; b->margin_top=mt; b->margin_bottom=mb;
    b->padding_left=pl; b->padding_right=pr; b->padding_top=pt; b->padding_bottom=pb;
    b->border_left=bl; b->border_right=br; b->border_top=bt; b->border_bottom=bb;

    float content_avail = avail_w - ml - mr;
    if(st->box_sizing == BoxSizing::BorderBox)
      content_avail = avail_w - ml - mr - bl - br - pl - pr;
    else
      content_avail = avail_w - ml - mr - bl - br - pl - pr;

    float w;
    if(!st->width.is_auto){
      w = resolve(st->width, avail_w - ml - mr, em_base);
      if(st->box_sizing == BoxSizing::ContentBox) w += bl + br + pl + pr;
    } else {
      w = content_avail + bl + br + pl + pr;
    }
    // min/max
    float minw = resolve(st->min_width, avail_w, em_base);
    float maxw = resolve(st->max_width, avail_w, em_base);
    if(st->box_sizing==BoxSizing::BorderBox){
      w = std::max(w, minw);
      if(maxw < 1e8f) w = std::min(w, maxw);
    } else {
      w = std::max(w, minw);
      if(maxw < 1e8f) w = std::min(w, maxw);
    }
    b->w = std::max(0.f, w);

    // margin: auto — centra el bloque dentro del contenedor (como un navegador).
    // Antes se ignoraba: resolve() devolvía 0 y todo quedaba pegado a la izquierda.
    if(!st->is_flex_item && (st->margin[3].is_auto || st->margin[1].is_auto)){
      float free_w = std::max(0.f, avail_w - b->w);
      if(st->margin[3].is_auto && st->margin[1].is_auto){
        b->margin_left = free_w * 0.5f;
        b->margin_right = free_w * 0.5f;
      } else if(st->margin[3].is_auto){
        b->margin_left = free_w;
        b->margin_right = 0.f;
      } else {
        b->margin_right = free_w;
        b->margin_left = 0.f;
      }
    }
  }

  float em_of(const Style* st){ return st ? st->font_size : 16.f; }

  // coloca hijos block verticalmente; devuelve alto del contenido
  void layout_block_children(LayoutBox* b, float x, float y, float content_w);

  // layout de contenido inline dentro de un contenedor (box con hijos Text/Atomic/Anonymous)
  void layout_inline_container(LayoutBox* container, float x, float y, float avail_w);

  // layout flex
  void layout_flex(LayoutBox* b, float x, float y, float content_w);

  void layout_box(LayoutBox* b, float x, float y, float avail_w);

  // La geometría interna de una caja depende solo del ancho disponible: si se
  // vuelve a pedir layout con el mismo ancho, basta trasladar el subárbol en
  // vez de recalcularlo. Sin esto, un DOM anidado de flex (Instagram, 42
  // niveles) re-layoutaba cada subárbol 3 veces por nivel → millones de cajas.
  std::unordered_map<const LayoutBox*, float> memo_avail;

  float measure_text_height(const Style* st, std::shared_ptr<Font>& font_out, float& ascent, float& descent);
};

float LayoutCtx::measure_text_height(const Style* st, std::shared_ptr<Font>& font_out,
                                     float& ascent, float& descent){
  auto& db = FontDb::get();
  std::string generic = "sans-serif";
  if(!st->font_family.empty()){
    std::string lf = to_lower(st->font_family.back());
    if(lf=="monospace") generic="monospace";
    else if(lf=="serif") generic="serif";
  }
  font_out = db.resolve(st->font_family, generic,
                        st->font_weight, st->font_style==FontStyle::Italic);
  if(!font_out) font_out = db.default_sans();
  float size = st->font_size;
  float upem = font_out ? font_out->units_per_em() : 1000.f;
  ascent = font_out ? font_out->ascent() * size / upem : size*0.8f;
  descent = font_out ? font_out->descent() * size / upem : size*0.2f;
  if(ascent + descent < 1) { ascent = size*0.8f; descent = size*0.2f; }
  return ascent + descent;
}

// ---------- inline layout con word-wrap ----------
namespace {

struct InlineItem {
  enum { Text, Atomic } type;
  LayoutBox* box = nullptr;      // para Atomic
  float seq = 0;                 // orden del hijo de contenedor (estable tras materializar)
  // para Text:
  std::string text;
  const Style* style = nullptr;
  std::shared_ptr<Font> font;
  float size = 0;
  float ascent = 0, descent = 0;
  bool hard_break = false;
  std::string href;
  Element* el = nullptr;
  // resultados
  float x=0, baseline=0, width=0;
};

void collect_inline(LayoutBox* container, std::vector<InlineItem>& items, float seq = -1){
  for(size_t ci = 0; ci < container->children.size(); ci++){
    auto& c = container->children[ci];
    // seq explícito > heredado > índice de hijo (orden en1ª pasada)
    float myseq = c->seq >= 0 ? c->seq : (seq >= 0 ? seq : (float)ci);
    if(c->kind == LayoutBox::Text){
      const Style* st = c->style;
      if(!st) continue;
      // <br> (o run materializado de un hard-break): forzar salto de línea
      if(c->el && c->el->tag == "br"){
        InlineItem hb;
        hb.type = InlineItem::Text;
        hb.style = st;
        hb.size = st->font_size;
        hb.hard_break = true;
        hb.text = "";
        hb.seq = myseq;
        hb.href = c->href;
        hb.el = c->el;
        items.push_back(std::move(hb));
        continue;
      }
      // dividir en palabras para wrap
      WhiteSpace ws = st->white_space;
      auto pieces = split_words(c->run.text, ws);
      if(pieces.empty()){
        continue;
      }
      for(auto& pc : pieces){
        InlineItem it;
        it.type = InlineItem::Text;
        it.style = st;
        it.size = st->font_size;
        auto& db = FontDb::get();
        std::string generic = "sans-serif";
        if(!st->font_family.empty()){
          std::string lf = to_lower(st->font_family.back());
          if(lf=="monospace") generic="monospace";
          else if(lf=="serif") generic="serif";
        }
        it.font = db.resolve(st->font_family, generic,
                             st->font_weight, st->font_style==FontStyle::Italic);
        if(!it.font) it.font = db.default_sans();
        float upem = it.font ? it.font->units_per_em() : 1000.f;
        it.ascent = it.font ? it.font->ascent()*it.size/upem : it.size*0.8f;
        it.descent = it.font ? it.font->descent()*it.size/upem : it.size*0.2f;
        it.hard_break = pc.hard_break;
        it.href = c->href;
        it.el = c->el;
        it.text = pc.hard_break ? "\n" : pc.text;
        it.seq = myseq;
        // medir ancho
        if(!pc.hard_break && !pc.text.empty()){
          it.width = measure_text_width(it.font.get(), it.size, pc.text, st->letter_spacing);
        }
        items.push_back(std::move(it));
        if(pc.trailing_space){
          InlineItem sp;
          sp.type = InlineItem::Text;
          sp.style = st;
          sp.size = st->font_size;
          sp.font = it.font;
          sp.ascent = it.ascent; sp.descent = it.descent;
          sp.text = " ";
          sp.width = measure_text_width(sp.font.get(), sp.size, " ", st->letter_spacing);
          sp.href = c->href;
          sp.seq = myseq;
          items.push_back(std::move(sp));
        }
      }
    } else if(c->kind == LayoutBox::Atomic){
      InlineItem it;
      it.type = InlineItem::Atomic;
      it.box = c.get();
      it.seq = myseq;
      c->seq = myseq;
      items.push_back(std::move(it));
    } else if(c->kind == LayoutBox::Line){
      // línea ya materializada (2ª pasada, p.ej. flex): recoger sus runs
      collect_inline(c.get(), items, myseq);
    } else if(c->kind == LayoutBox::Anonymous){
      collect_inline(c.get(), items, myseq);
    } else if(c->kind == LayoutBox::Block){
      // bloque dentro de contexto inline (raro): tratar como atomico ya layoutado
      InlineItem it;
      it.type = InlineItem::Atomic;
      it.box = c.get();
      it.seq = myseq;
      c->seq = myseq;
      items.push_back(std::move(it));
    }
  }
}

} // namespace

void LayoutCtx::layout_inline_container(LayoutBox* container, float x, float y, float avail_w){
  // pre-layout de atomicos (imágenes, inline-block) para conocer su tamaño
  for(auto& c : container->children){
    if(c->kind==LayoutBox::Atomic || c->kind==LayoutBox::Block)
      layout_box(c.get(), 0, 0, avail_w);
  }
  std::vector<InlineItem> items;
  collect_inline(container, items);
  // restaurar orden original de hijos tras materializar (Atomics fuera de línea)
  std::stable_sort(items.begin(), items.end(),
                   [](const InlineItem& a, const InlineItem& b){ return a.seq < b.seq; });
  if(items.empty()){
    // contenido vacío: alto de línea con estilo del contenedor
    const Style* st = container->style;
    if(st){
      std::shared_ptr<Font> f;
      float a,d;
      float lh = measure_text_height(st, f, a, d);
      float line_h = st->line_height_normal ? std::max(lh, st->font_size*1.2f) : st->line_height;
      container->h = line_h;
      container->w = avail_w;
      container->x = x; container->y = y;
    } else {
      container->h=0;
      // no tocar container->x/y/w: son border-box y el caller (layout_box/flex)
      // los fija; aquí x,y son el origen de CONTENIDO
    }
    return;
  }

  const Style* st = container->style;
  float line_h_default = 0;
  if(st){
    std::shared_ptr<Font> f; float a,d;
    float lh = measure_text_height(st, f, a, d);
    line_h_default = st->line_height_normal ? std::max(lh, st->font_size*1.2f) : st->line_height;
  }

  // construir líneas
  struct Line {
    std::vector<int> item_idx; // índices en items
    float width = 0;
    float ascent = 0, descent = 0;
    float y = 0;
    float height = 0;
    bool empty = true;
  };
  std::vector<Line> lines;
  Line cur;
  cur.empty = true;

  float max_w = avail_w;
  bool nowrap = st && (st->white_space==WhiteSpace::Nowrap || st->white_space==WhiteSpace::Pre);

  auto flush_line = [&](){
    lines.push_back(cur);
    cur = Line{};
  };

  // los trozos de palabra larga se añaden a `items` (las líneas los referencian
  // por índice) pero NO deben re-layoutearse: por eso el tope fijo. Además se
  // copia el item: push_back puede reallocar y dejar colgada la referencia.
  const size_t base_items = items.size();
  for(size_t i=0;i<base_items;i++){
    InlineItem it = items[i];
    if(it.type == InlineItem::Text && it.hard_break){
      flush_line();
      continue;
    }
    float w = it.type==InlineItem::Atomic ? (it.box->w + it.box->margin_left + it.box->margin_right) : it.width;
    float a = it.type==InlineItem::Atomic ? (it.box->style ? 0 : 0) : it.ascent;
    float d = it.type==InlineItem::Atomic ? 0 : it.descent;
    if(it.type==InlineItem::Atomic){
      // usar baseline del atomico si existe
      a = it.box->baseline > 0 ? it.box->baseline : it.box->h;
      d = it.box->h - a;
      if(d < 0) d = 0;
    }

    // ¿es espacio al inicio de línea? → descartar
    if(cur.empty && it.type==InlineItem::Text && !it.hard_break && it.text==" ")
      continue;

    if(!cur.empty && !nowrap && cur.width + w > max_w + 0.5f && it.type==InlineItem::Text &&
       it.text != " "){
      flush_line();
      // reintentar sin espacios iniciales
      if(it.text==" ") continue;
    }
    // palabra más larga que la línea → cortar por caracteres
    if(it.type==InlineItem::Text && w > max_w && it.text!=" " && !nowrap){
      // cortar en chunks
      // primero flush si hay contenido
      if(!cur.empty) flush_line();
      // dividir por codepoints
      size_t pos = 0;
      std::string s = it.text;
      while(pos < s.size()){
        // tomar codepoints hasta caber
        size_t take = pos;
        float width = 0;
        while(take < s.size()){
          uint32_t cp; int k = utf8_decode(s.data()+take, s.size()-take, cp);
          if(!k){ take++; continue; }
          float cw = measure_cp(it.font.get(), it.size, cp, it.style?it.style->letter_spacing:0);
          if(width + cw > max_w && take > pos) break;
          width += cw;
          take += k;
        }
        if(take == pos){ take = pos+1; } // progreso mínimo
        InlineItem chunk = it;
        chunk.text = s.substr(pos, take-pos);
        chunk.width = width;
        cur.item_idx.push_back((int)items.size());
        items.push_back(chunk);
        cur.width += width;
        cur.ascent = std::max(cur.ascent, chunk.ascent);
        cur.descent = std::max(cur.descent, chunk.descent);
        cur.empty = false;
        pos = take;
        if(pos < s.size()) flush_line();
      }
      continue;
    }

    cur.item_idx.push_back((int)i);
    cur.width += w;
    cur.ascent = std::max(cur.ascent, a);
    cur.descent = std::max(cur.descent, d);
    cur.empty = false;
  }
  if(!cur.empty) flush_line();

  if(lines.empty()){
    // línea vacía (solo whitespace)
    Line l;
    l.height = line_h_default;
    l.y = y;
    lines.push_back(l);
  }

  // posicionamiento vertical y horizontal
  float cy = y;
  TextAlign align = st ? st->text_align : TextAlign::Left;

  for(auto& line : lines){
    // altura de línea
    float content_h = line.ascent + line.descent;
    float line_h = line_h_default;
    if(st && !st->line_height_normal) line_h = st->line_height;
    else if(content_h > line_h) line_h = content_h;
    if(line_h < content_h) line_h = content_h;
    line.y = cy;
    line.height = line_h;

    float baseline = cy + (line_h - content_h)/2 + line.ascent;
    if(content_h <= 0) baseline = cy + line_h*0.8f;

    // offset horizontal
    float offset = 0;
    float slack = max_w - line.width;
    if(slack > 0){
      if(align==TextAlign::Center) offset = slack/2;
      else if(align==TextAlign::Right) offset = slack;
      else if(align==TextAlign::Justify && line.item_idx.size()>1){
        // justificar: distribuir espacios
        int spaces = 0;
        for(int idx : line.item_idx)
          if(items[idx].type==InlineItem::Text && items[idx].text==" ") spaces++;
        if(spaces>0){
          float extra = slack / spaces;
          float cx = x;
          for(int idx : line.item_idx){
            InlineItem& it = items[idx];
            it.x = cx;
            it.baseline = baseline;
            float w = it.type==InlineItem::Atomic ? (it.box->w+it.box->margin_left+it.box->margin_right) : it.width;
            if(it.type==InlineItem::Text && it.text==" ") w += extra;
            if(it.type==InlineItem::Atomic){
              LayoutBox* ab = it.box;
              float a = ab->baseline > 0 ? ab->baseline : ab->h;
              ab->x = cx + ab->margin_left;
              ab->y = baseline - a;
            }
            cx += w;
          }
          cy += line_h;
          continue;
        }
      }
    }
    float cx = x + offset;
    for(int idx : line.item_idx){
      InlineItem& it = items[idx];
      it.x = cx;
      it.baseline = baseline;
      if(it.type==InlineItem::Text){
        cx += it.width;
      } else {
        LayoutBox* ab = it.box;
        // alineación vertical del atomico respecto al baseline
        float a = ab->baseline;
        if(a <= 0) a = ab->h;
        ab->x = cx + ab->margin_left;
        ab->y = baseline - a;
        cx += ab->margin_left + ab->w + ab->margin_right;
      }
    }
    cy += line_h;
  }

  // materializar cajas Text con posiciones (creamos cajas Line con hijos Text posicionados)
  // limpiar hijos previos de tipo Line si re-layout
  {
    // (los Line/Text viejos se reemplazan abajo; Atomic y Block se conservan)
    // Estrategia: crear por cada línea una caja Line con hijos Text clonados posicionados,
    // y eliminar los Text/Anonymous originales (Atomic se conserva con su posición ya puesta).
    std::vector<std::unique_ptr<LayoutBox>> final_children;
    for(auto& c : container->children){
      if(c->kind==LayoutBox::Atomic) final_children.push_back(std::move(c));
      else if(c->kind==LayoutBox::Block) final_children.push_back(std::move(c));
      // Text/Anonymous se reemplazan por Lines abajo
    }
    container->children = std::move(final_children);

    // crear Lines
    for(auto& line : lines){
      auto lb = std::make_unique<LayoutBox>();
      lb->kind = LayoutBox::Line;
      lb->style = st;
      lb->x = x; lb->y = line.y;
      lb->w = max_w; lb->h = line.height;
      lb->el = container->el;
      for(int idx : line.item_idx){
        InlineItem& it = items[idx];
        if(it.type != InlineItem::Text) continue;
        auto tb = std::make_unique<LayoutBox>();
        tb->kind = LayoutBox::Text;
        tb->style = it.style;
        tb->href = it.href;
        tb->el = it.el;
        tb->run.text = it.text;
        tb->run.style = it.style;
        tb->run.font = it.font;
        tb->run.size = it.size;
        tb->run.x = it.x;
        tb->run.y = it.baseline;
        tb->run.width = it.width;
        tb->run.href = it.href;
        tb->run.el = it.el;
        tb->seq = it.seq;
        // geometría aproximada del run para hit-testing
        tb->x = it.x;
        tb->y = line.y;
        tb->w = it.width;
        tb->h = line.height;
        tb->baseline = it.baseline - line.y;
        lb->children.push_back(std::move(tb));
      }
      // los atomicos ya están posicionados globalmente; no se meten en la Line
      container->children.push_back(std::move(lb));
    }
  }

  // no tocar container->x/y/w/h: son border-box y el caller los fija.
  // x,y aquí son el origen de CONTENIDO (escribirlos desplazaba los items
  // de flex +13px); h lo recalcula layout_box o flex (stretch).
}

// ---------- layout de un box ----------
static void shift_subtree(LayoutBox* b, float dx, float dy){
  b->x += dx; b->y += dy;
  if(b->kind == LayoutBox::Text){ b->run.x += dx; b->run.y += dy; }
  for(auto& c : b->children) shift_subtree(c.get(), dx, dy);
}

void LayoutCtx::layout_box(LayoutBox* b, float x, float y, float avail_w){
  { // memo: mismo ancho → solo trasladar
    auto mi = memo_avail.find(b);
    if(mi != memo_avail.end() && mi->second == avail_w){
      float dx = (x + b->margin_left) - b->x;
      float dy = (y + b->margin_top) - b->y;
      if(dx != 0 || dy != 0) shift_subtree(b, dx, dy);
      return;
    }
    memo_avail[b] = avail_w;
  }

  const Style* st = b->style;
  float em = em_of(st);

  // absolute/fixed: posicionamiento respecto al contenedor posicionado o viewport
  // (el caller ya resolvió x,y para absolutes; aquí solo size)

  calc_box_geometry(b, avail_w, em);

  // margin auto horizontal: centrar
  if(st && st->width.is_auto && !st->margin[1].is_auto==false){ /* noop */ }
  if(st && st->margin[1].is_auto && st->margin[3].is_auto && st->width.is_auto){
    // block con margins auto → ya se llenó
  }

  float bx = x + b->margin_left;
  float by = y + b->margin_top;
  float content_w = b->content_w();
  float content_x = bx + b->border_left + b->padding_left;
  float content_y = by + b->border_top + b->padding_top;

  b->x = bx; b->y = by;

  if(b->kind == LayoutBox::Atomic){
    // imagen o inline-block
    if(b->is_image && b->el){
      Element* img = b->el;
      // atributos width/height o estilo ya en calc (width resuelto)
      float iw = b->w, ih = b->h;
      // si width auto → intrínseco
      const Style* ist = b->style;
      if(ist && ist->width.is_auto){
        float attr_w = 0, attr_h = 0;
        std::string aw = img->attr("width"), ah = img->attr("height");
        if(!aw.empty()){ double d; if(parse_double(aw,d)) attr_w=(float)d; }
        if(!ah.empty()){ double d; if(parse_double(ah,d)) attr_h=(float)d; }
        if(b->intrinsic_w > 0){
          iw = attr_w>0 ? attr_w : b->intrinsic_w;
          ih = attr_h>0 ? attr_h : b->intrinsic_h;
        } else {
          iw = attr_w>0 ? attr_w : 300;
          ih = attr_h>0 ? attr_h : (attr_w>0 ? attr_w*0.75f : 150);
        }
        if(attr_w>0 && attr_h>0){ iw=attr_w; ih=attr_h; }
        else if(b->intrinsic_w>0 && attr_w>0){ iw=attr_w; ih = attr_h>0?attr_h: b->intrinsic_h * (attr_w/b->intrinsic_w); }
        else if(b->intrinsic_w>0){ iw=b->intrinsic_w; ih=b->intrinsic_h; }
        // limitar al disponible
        if(iw > avail_w - b->margin_left - b->margin_right && iw>0){
          float scale = (avail_w - b->margin_left - b->margin_right)/iw;
          iw *= scale; ih *= scale;
        }
        b->w = iw + b->border_left + b->border_right + b->padding_left + b->padding_right;
        b->h = ih + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
      } else {
        // width/height del estilo
        float ihh;
        if(ist && !ist->height.is_auto) ihh = resolve(ist->height, 0, em);
        else if(b->intrinsic_w>0) ihh = b->intrinsic_h * (content_w>0 && b->intrinsic_w>0 ? (b->w - b->border_left - b->border_right - b->padding_left - b->padding_right)/b->intrinsic_w : 1);
        else ihh = 150;
        b->h = ihh + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
        b->w = b->w; // ya calculado
      }
      b->baseline = b->h;
      b->x = bx; b->y = by;
      return;
    }
    // inline-block con contenido
    layout_block_children(b, content_x, content_y, content_w);
    float auto_h = 0;
    // alto = suma de hijos si height auto
    if(st && st->height.is_auto){
      for(auto& c : b->children){
        auto bottom = c->y + c->h + c->margin_bottom;
        auto_h = std::max(auto_h, bottom - content_y);
      }
      float hh = resolve(st->height, 0, em);
      (void)hh;
      b->h = auto_h + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
      if(b->h < b->border_top + b->border_bottom + b->padding_top + b->padding_bottom)
        b->h = b->border_top + b->border_bottom + b->padding_top + b->padding_bottom + st->font_size*1.2f;
    } else {
      float hh = resolve(st->height, 0, em);
      if(st->box_sizing==BoxSizing::ContentBox) hh += b->border_top+b->border_bottom+b->padding_top+b->padding_bottom;
      b->h = hh;
    }
    b->baseline = b->h; // approx
    b->x = bx; b->y = by;
    return;
  }

  // block / anonymous / flex
  if(st && st->display==Display::Flex){
    layout_flex(b, content_x, content_y, content_w);
  } else {
    layout_block_children(b, content_x, content_y, content_w);
  }

  // altura
  float auto_h = 0;
  bool has_children = !b->children.empty();
  for(auto& c : b->children){
    if(c->kind==LayoutBox::Line) continue; // ya contado en inline
    float bottom = c->y + c->h + c->margin_bottom;
    auto_h = std::max(auto_h, bottom - content_y);
  }
  // para contenedores con solo líneas (el inline layout puso h en container)
  if(has_children){
    // si los hijos incluyen Lines, usar max bottom
    // (incluye ListItem: antes solo Block/Anonymous y los <li> se solapaban)
    for(auto& c : b->children){
      if(c->kind==LayoutBox::Line){
        auto_h = std::max(auto_h, (c->y + c->h) - content_y);
      }
    }
  }

  float final_h;
  if(st && !st->height.is_auto){
    final_h = resolve(st->height, 0, em);
    if(st->box_sizing==BoxSizing::ContentBox)
      final_h += b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
  } else {
    final_h = auto_h + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
    // min-height
    if(st){
      float minh = resolve(st->min_height, 0, em);
      final_h = std::max(final_h, minh + (st->box_sizing==BoxSizing::ContentBox ? b->border_top+b->border_bottom+b->padding_top+b->padding_bottom : 0));
    }
  }
  b->h = std::max(0.f, final_h);
  b->x = bx; b->y = by;
}

void LayoutCtx::layout_block_children(LayoutBox* b, float x, float y, float content_w){
  // separar: si hay Atomic/Text/Anonymous → contexto inline; si hay Block → block layout
  bool has_block = false, has_inline = false;
  for(auto& c : b->children){
    if(c->kind==LayoutBox::Block) has_block = true;
    else has_inline = true;
  }

  // todo inline → un solo layout inline del contenedor
  if(!has_block && has_inline){
    layout_inline_container(b, x, y, content_w);
    return;
  }

  float cy = y;
  bool first = true;
  float prev_margin_bottom = 0;
  bool prev_collapsed = false;

  for(auto& c : b->children){
    if(c->kind==LayoutBox::Line) continue;
    if(c->kind==LayoutBox::Text) continue; // raro: dentro de anon
    if(c->kind==LayoutBox::Block){
      // margin collapsing simple: mt' = max(mt, prev_mb) si ambos colapsan
      float mt = c->margin_top;
      if(first && !prev_collapsed){
        // primer hijo: el margin-top del padre... simplificado: aplicar tal cual
      }
      if(!first && prev_collapsed){
        mt = std::max(mt, prev_margin_bottom);
      }
      // reposicionar y con mt
      float use_y = cy + (first ? c->margin_top : mt);
      layout_box(c.get(), x, use_y, content_w);
      cy = c->y + c->h + c->margin_bottom;
      prev_margin_bottom = c->margin_bottom;
      prev_collapsed = (c->style && !c->style->margin[2].is_auto);
      first = false;
      continue;
    }
    if(c->kind==LayoutBox::Atomic){
      layout_box(c.get(), x, cy, content_w);
      cy = c->y + c->h + c->margin_bottom;
      first = false;
      prev_collapsed = false;
      continue;
    }
    // Text / Anonymous / Line → contexto inline agrupado
    // agrupar todos los consecutivos de nivel inline en un solo layout
    // (ya están agrupados en Anonymous en su mayoría)
    if(c->kind==LayoutBox::Text){
      // texto suelto sin anon — envolver
      layout_inline_container(b, x, cy, content_w);
      // solo una vez: si llegamos aquí, layoutamos todo el contenedor inline de golpe
      return;
    }
    layout_box(c.get(), x, cy, content_w);
    cy = c->y + c->h + c->margin_bottom;
    first = false;
    prev_collapsed = false;
  }

  // casos restantes: Anonymous/Atomic/Text ya tratados en el bucle
  (void)cy;
}

// ---------- flex ----------
void LayoutCtx::layout_flex(LayoutBox* b, float x, float y, float content_w){
  const Style* st = b->style;
  bool row = (st->flex_direction==FlexDirection::Row || st->flex_direction==FlexDirection::RowReverse);
  float gap = st->gap;

  // recolectar items visibles
  std::vector<LayoutBox*> items;
  for(auto& c : b->children){
    if(c->kind==LayoutBox::Block || c->kind==LayoutBox::Atomic || c->kind==LayoutBox::Anonymous ||
       c->kind==LayoutBox::Text){
      if(c->style && c->style->display==Display::None) continue;
      items.push_back(c.get());
    }
  }
  // ordenar por order
  std::stable_sort(items.begin(), items.end(), [](LayoutBox* a, LayoutBox* bb){
    float oa = a->style?a->style->order:0, ob = bb->style?bb->style->order:0;
    return oa < ob;
  });

  int n = (int)items.size();
  if(n==0){ b->x=x; b->y=y; return; }

  float inner = row ? content_w : (b->h > 0 ? b->h - b->border_top - b->border_bottom - b->padding_top - b->padding_bottom : 0);

  // 1) layout base de cada item con tamaño contenido (para medir)
  std::vector<float> base(n), grow(n), shrink(n), main(n), cross(n);
  float total_base = 0;
  for(int i=0;i<n;i++){
    LayoutBox* it = items[i];
    const Style* ist = it->style;
    // layout con ancho disponible (para medir contenido)
    if(row){
      layout_box(it, 0, 0, content_w); // provisional
      base[i] = it->w + it->margin_left + it->margin_right;
      if(ist && !ist->width.is_auto){
        base[i] = resolve(ist->width, content_w, em_of(ist));
        if(ist->box_sizing==BoxSizing::ContentBox) base[i] += it->border_left+it->border_right+it->padding_left+it->padding_right;
        base[i] += it->margin_left + it->margin_right;
      }
    } else {
      layout_box(it, 0, 0, content_w);
      if(ist && !ist->height.is_auto){
        base[i] = resolve(ist->height, 0, em_of(ist));
        if(ist->box_sizing==BoxSizing::ContentBox) base[i] += it->border_top+it->border_bottom+it->padding_top+it->padding_bottom;
      } else base[i] = it->h;
      base[i] += it->margin_top + it->margin_bottom;
    }
    grow[i] = ist ? ist->flex_grow : 0;
    shrink[i] = ist ? ist->flex_shrink : 1;
    // flex-basis
    if(ist && !ist->flex_basis.is_auto && !row){
      // basis aplica al main axis
    }
    total_base += base[i];
  }
  // gaps
  total_base += gap * (n-1);

  float free = inner - total_base;
  // distribuir grow
  if(free > 0){
    float total_grow = 0;
    for(int i=0;i<n;i++) total_grow += grow[i];
    if(total_grow > 0){
      for(int i=0;i<n;i++) base[i] += free * (grow[i]/total_grow);
    } else {
      // justify-content
      float extra = free;
      if(st->justify_content==JustifyContent::Center) items[0]->margin_left += 0; // manejar offset abajo
      (void)extra;
    }
  } else if(free < 0){
    float total_shrink = 0;
    for(int i=0;i<n;i++) total_shrink += shrink[i]*base[i];
    if(total_shrink > 0){
      for(int i=0;i<n;i++) base[i] += free * ((shrink[i]*base[i])/total_shrink);
      for(int i=0;i<n;i++) base[i] = std::max(0.f, base[i]);
    }
  }

  // offset por justify-content cuando no hay grow
  float justify_offset = 0, justify_extra = 0;
  {
    float used = 0;
    for(int i=0;i<n;i++) used += base[i];
    used += gap*(n-1);
    float slack = inner - used;
    if(slack > 0 && (grow[0]==0 || true)){
      switch(st->justify_content){
        case JustifyContent::Center: justify_offset = slack/2; break;
        case JustifyContent::FlexEnd: justify_offset = slack; break;
        case JustifyContent::SpaceBetween:
          if(n>1){ justify_extra = slack/(n-1); } break;
        case JustifyContent::SpaceAround:
          if(n>0){ justify_extra = slack/n; justify_offset = justify_extra/2; } break;
        case JustifyContent::SpaceEvenly:
          if(n>0){ justify_extra = slack/(n+1); justify_offset = justify_extra; } break;
        default: break;
      }
      if(grow[0]>0){ justify_offset = 0; justify_extra = 0; }
    }
  }

  // posicionar
  float main_pos = (row ? x : y) + justify_offset;
  float cross_max = 0;
  std::vector<float> cross_sizes(n);
  for(int i=0;i<n;i++){
    LayoutBox* it = items[i];
    const Style* ist = it->style;
    if(row){
      // re-layout con ancho = base[i] - margins
      float item_w = base[i] - it->margin_left - it->margin_right;
      // guardar margins
      float ml=it->margin_left, mr=it->margin_right, mt=it->margin_top, mb=it->margin_bottom;
      layout_box(it, main_pos + ml, y, item_w);
      it->x = main_pos + ml;
      it->margin_left=ml; it->margin_right=mr; it->margin_top=mt; it->margin_bottom=mb;
      it->w = item_w; // forzar
      // re-layout children con el ancho forzado
      calc_box_geometry(it, item_w + ml + mr, em_of(ist));
      it->x = main_pos + it->margin_left;
      float cx0 = it->x + it->border_left + it->padding_left;
      float cw0 = it->content_w();
      if(ist && ist->display==Display::Flex) layout_flex(it, cx0, it->y + it->border_top + it->padding_top, cw0);
      else layout_block_children(it, cx0, it->y + it->border_top + it->padding_top, cw0);
      // altura auto
      if(ist && ist->height.is_auto){
        float ah=0;
        for(auto& cc : it->children) ah = std::max(ah, (cc->y+cc->h+cc->margin_bottom) - (it->y+it->border_top+it->padding_top));
        it->h = ah + it->border_top+it->border_bottom+it->padding_top+it->padding_bottom;
      }
      cross_sizes[i] = it->h + it->margin_top + it->margin_bottom;
      cross_max = std::max(cross_max, cross_sizes[i]);
      main_pos += base[i] + gap + justify_extra;
    } else {
      float item_h = base[i] - it->margin_top - it->margin_bottom;
      float ml=it->margin_left, mr=it->margin_right, mt=it->margin_top, mb=it->margin_bottom;
      layout_box(it, x, main_pos + mt, content_w);
      it->y = main_pos + mt;
      it->margin_left=ml; it->margin_right=mr; it->margin_top=mt; it->margin_bottom=mb;
      // forzar alto
      calc_box_geometry(it, content_w, em_of(ist));
      it->y = main_pos + it->margin_top;
      float cx0 = it->x + it->border_left + it->padding_left;
      float cw0 = it->content_w();
      if(ist && ist->display==Display::Flex) layout_flex(it, cx0, it->y+it->border_top+it->padding_top, cw0);
      else layout_block_children(it, cx0, it->y+it->border_top+it->padding_top, cw0);
      if(!ist->height.is_auto){
        float hh = resolve(ist->height, 0, em_of(ist));
        if(ist->box_sizing==BoxSizing::ContentBox) hh += it->border_top+it->border_bottom+it->padding_top+it->padding_bottom;
        it->h = hh;
      }
      cross_sizes[i] = it->w + it->margin_left + it->margin_right;
      cross_max = std::max(cross_max, cross_sizes[i]);
      main_pos += base[i] + gap + justify_extra;
    }
  }

  // cross-axis: stretch / align
  // Si el contenedor es auto-height, b->h aún no está calculado (1ª pasada);
  // usar el mayor de los items como espacio disponible.
  float cross_avail;
  if(!row){
    cross_avail = content_w;
  } else if(!st->height.is_auto){
    float hh = resolve(st->height, 0, em_of(st));
    if(st->box_sizing==BoxSizing::ContentBox)
      hh += b->border_top+b->border_bottom+b->padding_top+b->padding_bottom;
    cross_avail = hh - b->border_top - b->border_bottom - b->padding_top - b->padding_bottom;
  } else {
    cross_avail = cross_max;
  }
  for(int i=0;i<n;i++){
    LayoutBox* it = items[i];
    const Style* ist = it->style;
    AlignItems ai = st->align_items;
    if(ist && ist->align_items != AlignItems::Stretch) ai = st->align_items;
    (void)ai;
    if(row){
      float item_cross = it->h + it->margin_top + it->margin_bottom;
      float slack = cross_avail - item_cross;
      if(st->align_items==AlignItems::Stretch && ist && ist->height.is_auto){
        float new_h = it->h + slack;
        if(new_h > 0){
          it->h = new_h;
          // re-layout hijos si es block
          if(!it->children.empty()){
            float cx0 = it->x + it->border_left + it->padding_left;
            float cy0 = it->y + it->border_top + it->padding_top;
            layout_block_children(it, cx0, cy0, it->content_w());
          }
        }
      } else if(st->align_items==AlignItems::Center){
        it->y = y + (cross_avail - item_cross)/2 + it->margin_top;
      } else if(st->align_items==AlignItems::FlexEnd){
        it->y = y + cross_avail - item_cross + it->margin_top;
      } else {
        it->y = y + it->margin_top;
      }
    } else {
      float item_cross = it->w + it->margin_left + it->margin_right;
      float slack = content_w - item_cross;
      if(st->align_items==AlignItems::Stretch && ist && ist->width.is_auto && slack>0){
        // estirar ancho
        it->w += slack;
      } else if(st->align_items==AlignItems::Center){
        it->x = x + (content_w - item_cross)/2 + it->margin_left;
      } else if(st->align_items==AlignItems::FlexEnd){
        it->x = x + content_w - item_cross + it->margin_left;
      }
    }
  }

  // alto auto del flex
  if(row){
    float max_bottom = y;
    for(int i=0;i<n;i++) max_bottom = std::max(max_bottom, items[i]->y + items[i]->h + items[i]->margin_bottom);
    b->h = (max_bottom - y) + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom
           - (b->y + b->border_top + b->padding_top - y);
    // simplificación: alto desde top del border-box
    float content_bottom = max_bottom;
    b->h = (content_bottom - (b->y + b->border_top + b->padding_top)) + b->border_top + b->border_bottom + b->padding_top + b->padding_bottom;
    if(!st->height.is_auto){
      float hh = resolve(st->height, 0, em_of(st));
      if(st->box_sizing==BoxSizing::ContentBox) hh += b->border_top+b->border_bottom+b->padding_top+b->padding_bottom;
      b->h = hh;
    }
  } else {
    float max_right = x;
    for(int i=0;i<n;i++) max_right = std::max(max_right, items[i]->x + items[i]->w + items[i]->margin_right);
    if(st->width.is_auto){
      b->w = (max_right - (b->x + b->border_left + b->padding_left)) + b->border_left + b->border_right + b->padding_left + b->padding_right;
    }
  }
}

} // namespace

// ======================== API pública ========================
LayoutResult layout_document(Document* doc, const Stylesheet& sheet,
                             float viewport_w, float viewport_h){
  LayoutResult result;
  result.viewport_w = viewport_w;
  result.viewport_h = viewport_h;

  if(!doc || !doc->root){
    return result;
  }

  // hoja UA + autor combinadas: parseamos UA una vez (static)
  static Stylesheet ua_sheet = []{
    return parse_css(UA_CSS, "about:ua");
  }();
  // combinación: las reglas de autor deben ir después de UA para ganar por orden.
  // Solución: concatener hojas — creamos una hoja combinada con reglas UA primero.
  static Stylesheet combined;
  static bool combined_ready = false;
  // Nota: la hoja de autor cambia por documento; construimos combinada por llamada
  // (costo aceptable: solo reglas, no re-parseamos UA).
  Stylesheet merged;
  merged.rules = ua_sheet.rules;
  merged.media_blocks = ua_sheet.media_blocks;
  // autor: copiar reglas (los selectores ya tienen specificity/order propios)
  // el order de autor debe ser mayor que UA → reasignar
  int base_order = 1000000;
  for(auto& r : sheet.rules){
    StyleRule rc = r;
    for(auto& sel : rc.selectors) sel.order = base_order + sel.order;
    merged.rules.push_back(std::move(rc));
  }
  for(auto& mb : sheet.media_blocks){
    merged.media_blocks.push_back(mb);
  }
  (void)combined_ready; (void)combined;

  const bool lt_timing = getenv("JPB_TIMING") != nullptr;
  auto lt_now = []{ return std::chrono::steady_clock::now(); };
  auto lt_ms = [](auto a){ return (double)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-a).count()/1000.0; };
  auto lt_t0 = lt_now();

  StyleCtx sc;
  sc.doc = doc;
  sc.sheet = &merged;
  sc.styles = &result.styles;
  sc.vw = viewport_w;
  sc.vh = viewport_h;

  ElementRefStore refs;
  sc.refs = &refs;
  // Vive durante TODO layout_document: los ElementRef guardan punteros a estos
  // vectores (siblings) y compute_style los usa después de construir las refs.
  // Antes era local del bloque y quedaba destruido → use-after-free con
  // selectores como :last-child (crash real cargando github.com).
  std::deque<std::vector<ElementRef>> sib_storage;

  // construir refs enlazados (BFS por niveles con vectores estables)
  {
    // cola de (element, parent_ref)
    struct Item { Element* el; ElementRef* parent; int nth; bool root; };
    std::deque<Item> q;
    // raíz: <html>
    Element* root_el = doc->root.get();
    q.push_back({root_el, nullptr, 0, true});
    while(!q.empty()){
      Item it = q.front(); q.pop_front();
      ElementRef* pr = refs.make(it.el, it.parent, it.nth, it.root);
      (void)pr;
      // crear vector de hermanos para los hijos
      // (los refs hijos necesitan siblings — los creamos al procesar cada padre)
      int nth = 0;
      for(auto& c : it.el->children){
        if(c->type != Node::ElementNode) continue;
        q.push_back({static_cast<Element*>(c.get()), refs.by_el[it.el], nth++, false});
      }
    }
    // segunda pasada: enlazar siblings — necesitamos vectors estables por padre.
    // Reconstruimos: para cada elemento, sus hijos elementales deben compartir un vector.
    // Como ya tenemos refs con parent, construimos los vectores ahora.
    // agrupar hijos por padre
    // recorremos de nuevo en orden y creamos el vector del padre al primero verlo
    std::unordered_map<const Element*, std::vector<ElementRef>*> sib_map;
    q.push_back({root_el, nullptr, 0, true});
    // limpiar refs para rehacer con siblings
    refs.pool.clear(); refs.by_el.clear();

    struct Item2 { Element* el; ElementRef* parent; int nth; bool root; std::vector<ElementRef>* sibs; };
    std::deque<Item2> q2;
    q2.push_back({root_el, nullptr, 0, true, nullptr});
    while(!q2.empty()){
      Item2 it = q2.front(); q2.pop_front();
      ElementRef* pr = refs.make(it.el, it.parent, it.nth, it.root);
      pr->siblings = it.sibs;
      if(it.sibs && it.nth < (int)it.sibs->size()){
        // apuntar el slot del vector a los mismos datos — el vector contiene copias;
        // debemos sincronizar: mejor que siblings apunte al vector y el slot se use
        // como "self" para el padre... Para matching se usa el ref de ctx.refs[el],
        // con siblings = vector de copias de los hijos. El índice y datos de cada
        // hijo están en el vector; pero el ref usado al matchear es ctx.refs[el]
        // que sí tiene siblings bien apuntado + index. Los datos de cada hermano
        // (tag, id...) se leen del vector para el matching de hermanos → OK si
        // el vector está completo y actualizado.
      }
      // vector de hijos
      std::vector<ElementRef>* child_sibs = nullptr;
      int count = 0;
      for(auto& c : it.el->children) if(c->type==Node::ElementNode) count++;
      if(count > 0){
        sib_storage.push_back(std::vector<ElementRef>());
        child_sibs = &sib_storage.back();
        child_sibs->reserve(count);
        int nth = 0;
        for(auto& c : it.el->children){
          if(c->type != Node::ElementNode) continue;
          Element* ce = static_cast<Element*>(c.get());
          ElementRef cr;
          cr.tag = ce->tag;
          cr.id = ce->attr("id");
          cr.attributes = &ce->attrs;
          cr.parent = pr;
          cr.index_in_parent = nth;
          child_sibs->push_back(cr);
          q2.push_back({ce, pr, nth, false, child_sibs});
          nth++;
        }
      }
      // el ref propio debe tener siblings = vector de HERMANOS (it.sibs) — ya asignado
      // y para matchear "self" usamos pr que tiene parent + siblings + index ✓
      (void)pr;
    }
    // Nota: los refs en by_el tienen siblings apuntando al vector correcto,
    // pero las copias en los vectores podrían desincronizarse si algo muta — no muta.
  }

  double lt_refs = lt_timing ? lt_ms(lt_t0) : 0; lt_t0 = lt_now();

  // construir cajas + estilos
  BoxBuild bb;
  bb.sc = &sc;
  auto root = std::make_unique<LayoutBox>();
  root->kind = LayoutBox::Block;
  root->el = doc->root.get();
  const Style* root_style = sc.compute(doc->root.get(), nullptr, false);
  root->style = root_style;
  root->href = "";

  bb.build_children(doc->root.get(), root.get(), root_style, "");
  if(lt_timing) fprintf(stderr, "[lt] refs=%.0f estilos=%.0f ms\n", lt_refs, lt_ms(lt_t0));
  lt_t0 = lt_now();

  // layout
  LayoutCtx lc;
  lc.vw = viewport_w;
  lc.vh = viewport_h;
  LayoutBox* r = root.get();
  lc.layout_box(r, 0, 0, viewport_w);
  if(lt_timing) fprintf(stderr, "[lt] posicionamiento=%.0f ms\n", lt_ms(lt_t0));
  // el html suele necesitar height auto completo
  if(root_style && root_style->height.is_auto){
    float maxb = 0;
    for(auto& c : r->children)
      maxb = std::max(maxb, c->y + c->h + c->margin_bottom);
    if(maxb > 0)
      r->h = maxb - r->y + r->border_top + r->border_bottom + r->padding_top + r->padding_bottom
             - (r->border_top + r->padding_top) + (r->border_top + r->padding_top);
    // mejor: desde el top del border-box
    if(maxb > 0){
      float top_content = r->y + r->border_top + r->padding_top;
      r->h = (maxb - top_content) + r->border_top + r->border_bottom + r->padding_top + r->padding_bottom;
    }
  }

  result.document_height = r->y + r->h;
  result.root = std::move(root);
  return result;
}

} // namespace jp
