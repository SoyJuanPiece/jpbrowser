// html.cpp — tokenizer HTML + construcción de árbol (subset práctico del spec WHATWG)
#include "html.hpp"
#include "util.hpp"
#include <algorithm>
#include <cstring>

namespace jp {

// ---------- utilidades del árbol ----------
Element* Document::body() const {
  return const_cast<Document*>(this)->query_tag("body");
}
Element* Document::head() const {
  return const_cast<Document*>(this)->query_tag("head");
}

void Document::for_each(const std::function<void(Element*)>& fn) const {
  std::function<void(Node*)> walk = [&](Node* n){
    if(!n) return;
    if(n->type == Node::ElementNode) fn(static_cast<Element*>(n));
    for(auto& c : n->children) walk(c.get());
  };
  walk(root.get());
}

Element* Document::query_tag(std::string_view tag) const {
  Element* found = nullptr;
  const_cast<Document*>(this)->for_each([&](Element* e){
    if(!found && e->tag == tag) found = e;
  });
  return found;
}

std::vector<Element*> Document::query_all(std::string_view tag) const {
  std::vector<Element*> out;
  const_cast<Document*>(this)->for_each([&](Element* e){
    if(e->tag == tag) out.push_back(e);
  });
  return out;
}

std::vector<std::string> Document::stylesheets() const {
  std::vector<std::string> out;
  for_each([&](Element* e){
    if(e->tag == "link"){
      std::string rel = to_lower(e->attr("rel"));
      if(rel.find("stylesheet") != std::string::npos){
        std::string href = e->attr("href");
        if(!href.empty()) out.push_back(href);
      }
    }
    if(e->tag == "style") { /* inline lo maneja el engine */ }
  });
  return out;
}

std::string escape_text(std::string_view s){ return html_escape(s); }

// ---------- tokenizer ----------
namespace {

const char* VOID_TAGS[] = {
  "area","base","br","col","embed","hr","img","input","link","meta",
  "param","source","track","wbr", nullptr
};
bool is_void_tag(const std::string& t){
  for(int i=0; VOID_TAGS[i]; i++) if(t==VOID_TAGS[i]) return true;
  return false;
}

// elementos raw text (contenido sin parsear)
bool is_raw_text(const std::string& t){
  return t=="script" || t=="style" || t=="textarea" || t=="title" ||
         t=="xmp" || t=="iframe" || t=="noembed" || t=="noframes" || t=="noscript";
}

struct TreeBuilder {
  std::string_view src;
  size_t pos = 0;
  std::unique_ptr<Element> html_el;   // <html> raíz
  Element* head_el = nullptr;
  Element* body_el = nullptr;
  std::vector<Element*> open;         // pila de elementos abiertos
  std::string title;
  std::string charset = "utf-8";
  int in_head_depth = 0;
  bool seen_body = false;
  bool in_raw = false;
  std::string raw_tag;

  explicit TreeBuilder(std::string_view s): src(s) {}

  char cur() const { return pos < src.size() ? src[pos] : '\0'; }
  char at(size_t i) const { return pos+i < src.size() ? src[pos+i] : '\0'; }
  bool eof() const { return pos >= src.size(); }

  Element* make_el(const std::string& tag){
    auto e = std::make_unique<Element>();
    e->tag = tag;
    Element* p = e.get();
    if(!html_el){
      html_el = std::move(e);
      html_el->tag = "html";
      open.push_back(html_el.get());
      return html_el.get();
    }
    return p;
  }

  void ensure_html_body(){
    if(!html_el){
      html_el = std::make_unique<Element>();
      html_el->tag = "html";
      open.push_back(html_el.get());
    }
    if(!head_el){
      auto h = std::make_unique<Element>();
      h->tag = "head";
      head_el = h.get();
      html_el->children.push_back(std::move(h));
      head_el->parent = html_el.get();
    }
    if(!body_el){
      auto b = std::make_unique<Element>();
      b->tag = "body";
      body_el = b.get();
      html_el->children.push_back(std::move(b));
      body_el->parent = html_el.get();
      seen_body = true;
    }
  }

  Element* current(){
    ensure_html_body();
    if(!open.empty() && open.back() != html_el.get()){
      // si estamos en <head> y llegó contenido de body, movernos a body
      if(open.back() == head_el){
        open.pop_back();
        open.push_back(body_el);
      }
      return open.back();
    }
    return body_el;
  }

  void push(Element* e){
    ensure_html_body();
    if(open.empty()) open.push_back(html_el.get());
    open.push_back(e);
  }

  void pop_to(const std::string& tag){
    for(size_t i=open.size(); i>1; i--){
      if(open[i-1]->tag == tag){
        open.resize(i-1);
        return;
      }
    }
    // no encontrado: no hacemos nada destructivo
  }

  void pop_if(const std::string& tag){
    if(!open.empty() && open.back()->tag == tag) open.pop_back();
  }

  // auto-cierra <p> cuando llega un bloque
  void implicit_p_close(const std::string& newtag){
    static const char* BLOCKS[] = {
      "address","article","aside","blockquote","center","details","dialog",
      "dir","div","dl","fieldset","figcaption","figure","footer","form",
      "h1","h2","h3","h4","h5","h6","header","hgroup","hr","main","menu",
      "nav","ol","p","pre","section","summary","table","ul", nullptr
    };
    if(!open.empty() && open.back()->tag == "p"){
      for(int i=0; BLOCKS[i]; i++){
        if(newtag == BLOCKS[i]){ open.pop_back(); return; }
      }
    }
    // <li> cierra <li>, <dt>/<dd> cierran los suyos, <td>/<th> etc.
    if((newtag=="li" && !open.empty() && open.back()->tag=="li") ||
       ((newtag=="dt"||newtag=="dd") && !open.empty() && (open.back()->tag=="dt"||open.back()->tag=="dd")) ||
       ((newtag=="td"||newtag=="th") && !open.empty() && (open.back()->tag=="td"||open.back()->tag=="th")) ||
       (newtag=="tr" && !open.empty() && open.back()->tag=="tr") ||
       ((newtag=="option") && !open.empty() && open.back()->tag=="option")){
      open.pop_back();
    }
    // heading cierra heading
    if(newtag.size()==2 && newtag[0]=='h' && newtag[1]>='1' && newtag[1]<='6' &&
       !open.empty() && open.back()->tag.size()==2 && open.back()->tag[0]=='h' &&
       open.back()->tag[1]>='1' && open.back()->tag[1]<='6'){
      open.pop_back();
    }
    // </p> implícito no viene; formato de finalización:
    if(newtag=="form" || newtag=="body" || newtag=="html"){ /* nada */ }
  }

  void add_text(const std::string& txt){
    if(txt.empty()) return;
    ensure_html_body();
    Element* parent;
    if(!open.empty() && open.back() != html_el.get()) parent = open.back();
    else parent = body_el ? body_el : html_el.get();
    // si parent es head y el texto no es whitespace, ir a body
    if(parent == head_el){
      open.pop_back();
      open.push_back(body_el);
      parent = body_el;
    }
    auto n = std::make_unique<Node>();
    n->type = Node::TextNode;
    n->data = txt;
    n->parent = parent;
    parent->children.push_back(std::move(n));
  }

  void add_comment(const std::string& txt){
    ensure_html_body();
    Element* parent = (!open.empty() && open.back()!=html_el.get()) ? open.back() : (body_el?body_el:html_el.get());
    auto n = std::make_unique<Node>();
    n->type = Node::CommentNode;
    n->data = txt;
    n->parent = parent;
    parent->children.push_back(std::move(n));
  }

  void add_doctype(const std::string& txt){
    if(!html_el) ensure_html_body();
    auto n = std::make_unique<Node>();
    n->type = Node::DoctypeNode;
    n->data = txt;
    n->parent = html_el.get();
    html_el->children.insert(html_el->children.begin(), std::move(n));
  }

  std::string read_tag_name(){
    std::string t;
    while(!eof() && !is_ascii_space(cur()) && cur()!='>' && cur()!='/'){
      t.push_back(to_lower(cur())); pos++;
    }
    return t;
  }

  void skip_ws(){ while(!eof() && is_ascii_space(cur())) pos++; }

  // lee atributos hasta '>' o '/>'
  void read_attrs(Element* e){
    for(;;){
      skip_ws();
      if(eof()) return;
      if(cur()=='>'){ pos++; return; }
      if(cur()=='/'){ pos++; continue; }
      std::string name;
      while(!eof() && !is_ascii_space(cur()) && cur()!='=' && cur()!='>' && cur()!='/'){
        name.push_back(to_lower(cur())); pos++;
      }
      if(name.empty()){ pos++; continue; }
      skip_ws();
      std::string value;
      if(!eof() && cur()=='='){
        pos++; skip_ws();
        if(!eof() && (cur()=='"' || cur()=='\'')){
          char q = cur(); pos++;
          while(!eof() && cur()!=q){ value.push_back(cur()); pos++; }
          if(!eof()) pos++;
        } else {
          while(!eof() && !is_ascii_space(cur()) && cur()!='>'){ value.push_back(cur()); pos++; }
        }
      }
      e->set_attr(name, html_unescape(value));
    }
  }

  void run(){
    ensure_html_body();
    while(!eof()){
      if(in_raw){
        // buscar </tag>
        std::string close = "</" + raw_tag;
        std::string lower_src; // buscar case-insensitive sin copiar todo: scan manual
        size_t found = std::string_view::npos;
        size_t i = pos;
        while(i + close.size() <= src.size()){
          bool match = true;
          for(size_t k=0;k<close.size();k++){
            if(to_lower(src[i+k]) != close[k]){ match=false; break; }
          }
          if(match){ found = i; break; }
          i++;
        }
        if(found == std::string_view::npos){
          add_text(std::string(src.substr(pos)));
          pos = src.size();
          in_raw = false;
          break;
        }
        if(found > pos) add_text(std::string(src.substr(pos, found-pos)));
        pos = found + close.size();
        // saltar hasta '>'
        while(!eof() && cur()!='>') pos++;
        if(!eof()) pos++;
        pop_if(raw_tag);
        in_raw = false;
        continue;
      }

      if(cur()=='<'){
        if(at(1)=='!'){
          // comentario o doctype o CDATA
          if(at(2)=='-' && at(3)=='-'){
            pos += 4;
            std::string txt;
            while(!eof()){
              if(cur()=='-' && at(1)=='-' && at(2)=='>'){ pos+=3; break; }
              txt.push_back(cur()); pos++;
            }
            add_comment(txt);
          } else {
            // <!DOCTYPE ...> u otro
            std::string txt;
            pos++; // '<'
            while(!eof() && cur()!='>'){ txt.push_back(cur()); pos++; }
            if(!eof()) pos++;
            if(to_lower(txt).find("doctype") != std::string::npos) add_doctype(txt);
          }
          continue;
        }
        if(at(1)=='/'){
          // end tag
          pos += 2;
          std::string tag = read_tag_name();
          while(!eof() && cur()!='>') pos++;
          if(!eof()) pos++;
          if(tag.empty()) continue;
          if(tag=="title" && head_el){ /* ok */ }
          // ¿cerrar raw?
          // pop hasta encontrar tag (si está en la pila)
          bool found = false;
          for(size_t i=open.size(); i>1; i--) if(open[i-1]->tag==tag){ found=true; break; }
          if(found) pop_to(tag);
          else if(tag=="p"){
            // </p> sin <p> abierto: crear párrafo vacío e inmediatamente cerrarlo
            ensure_html_body();
            auto p = std::make_unique<Element>(); p->tag="p";
            Element* pe = p.get();
            pe->parent = body_el;
            body_el->children.push_back(std::move(p));
          }
          continue;
        }
        if(is_ascii_space(at(1))){
          // '<' literal seguido de espacio
          add_text("<");
          pos++;
          continue;
        }
        if(!((at(1)>='a'&&at(1)<='z')||(at(1)>='A'&&at(1)<='Z'))){
          add_text("<");
          pos++;
          continue;
        }
        // start tag
        pos++; // '<'
        std::string tag = read_tag_name();
        if(tag.empty()) continue;
        auto el = std::make_unique<Element>();
        el->tag = tag;
        Element* e = el.get();
        // atributos: si el elemento aún no está en el árbol, los leemos y luego insertamos
        read_attrs(e);

        // elementos especiales
        if(tag=="html"){ if(html_el){ /* fusionar atributos */ for(auto&[k,v]:e->attrs) html_el->set_attr(k,v); continue; } }

        implicit_p_close(tag);

        // insertar en el lugar correcto
        ensure_html_body();
        Node* parent;
        if(tag=="head"){
          if(head_el){ continue; }
          parent = html_el.get();
        } else if(tag=="body" || tag=="frameset"){
          if(!body_el){
            parent = html_el.get();
          } else {
            // body ya existe: ignorar segundo body pero usar el actual
            for(auto&[k,v]:e->attrs) body_el->set_attr(k,v);
            continue;
          }
        } else if(tag=="title" || tag=="meta" || tag=="link" || tag=="base" || tag=="style" || tag=="script" || tag=="noscript"){
          if(!seen_body && head_el && (tag!="script" || !seen_body)){
            // dentro de head si estamos antes de body
            if(open.empty() || open.back()==html_el.get() || open.back()==head_el){
              if(open.back()==head_el) parent = head_el;
              else { parent = head_el; }
            } else parent = open.back();
          } else parent = current();
        } else if(tag=="li" || tag=="dt" || tag=="dd" || tag=="tr" || tag=="td" || tag=="th" ||
                  tag=="option" || tag=="thead" || tag=="tbody" || tag=="tfoot"){
          parent = current();
        } else {
          parent = current();
        }

        // título especial
        if(tag=="title"){
          // leer contenido crudo hasta </title>
          std::string txt;
          while(!eof()){
            if(cur()=='<' && at(1)=='/' ){
              size_t save=pos; pos+=2;
              std::string t2 = read_tag_name();
              if(t2=="title"){ while(!eof()&&cur()!='>')pos++; if(!eof())pos++; break; }
              pos = save;
            }
            txt.push_back(cur()); pos++;
          }
          title = trim(txt);
          continue;
        }
        if(tag=="meta"){
          // charset
          std::string cs = to_lower(e->attr("charset"));
          if(cs.empty()){
            std::string http = to_lower(e->attr("http-equiv"));
            std::string content = e->attr("content");
            if(http=="content-type"){
              std::string t, ch; parse_ct_sim(content, t, ch);
              if(!ch.empty()) charset = ch;
            }
          } else charset = cs;
          continue; // void-ish: no empujar
        }
        if(tag=="base"){
          // href — lo toma el engine vía stylesheets/base; guardamos en attrs
          continue;
        }

        // ¿raw text?
        bool raw = is_raw_text(tag) && !is_void_tag(tag);

        // insertar
        if(tag=="head"){
          el->parent = html_el.get();
          html_el->children.push_back(std::move(el));
          head_el = e;
          open.push_back(head_el);
          continue;
        }
        if(tag=="body"){
          el->parent = html_el.get();
          html_el->children.push_back(std::move(el));
          body_el = e;
          open.push_back(body_el);
          seen_body = true;
          continue;
        }

        el->parent = parent;
        parent->children.push_back(std::move(el));

        if(raw && !is_void_tag(tag)){
          in_raw = true;
          raw_tag = tag;
          // el elemento queda abierto en la pila
          open.push_back(e);
          continue;
        }
        if(!is_void_tag(tag)){
          // si acabamos de meter algo en head y es un bloque de contenido, cerrar head
          if(!seen_body && head_el && tag!="meta" && tag!="link" && tag!="base" &&
             tag!="title" && tag!="style" && tag!="script" && tag!="noscript"){
            if(open.back()==head_el) open.pop_back();
            if(open.back()!=body_el) open.push_back(body_el);
          }
          push(e);
        }
        continue;
      }
      // texto normal
      size_t start = pos;
      while(!eof() && cur()!='<') pos++;
      std::string txt(src.substr(start, pos-start));
      // normalizar: colapsar? no — preservamos para <pre>
      add_text(html_unescape(txt));
    }

    // limpiar pila
    open.clear();
    if(!html_el) ensure_html_body();
    // si body no existe aún (doc vacío)
    ensure_html_body();
  }

  static void parse_ct_sim(const std::string& content, std::string& type, std::string& charset){
    parse_content_type_sim(content, type, charset);
  }
  static void parse_content_type_sim(const std::string& v, std::string& type, std::string& charset){
    auto parts = split(v, ';');
    type = trim(parts.empty()?"":parts[0]);
    for(size_t i=1;i<parts.size();i++){
      auto p = trim(parts[i]);
      if(starts_with(to_lower(p), "charset=")){
        charset = trim(p.substr(8));
        if(charset.size()>=2 && (charset.front()=='"'||charset.front()=='\''))
          charset = charset.substr(1, charset.size()-2);
        charset = to_lower(charset);
      }
    }
  }
};

} // namespace

std::unique_ptr<Document> parse_html(std::string_view html, const std::string& base_url){
  auto doc = std::make_unique<Document>();
  doc->base_url = base_url;

  TreeBuilder tb(html);
  tb.run();
  doc->root = std::move(tb.html_el);
  doc->title = tb.title;
  doc->charset = tb.charset;
  if(!doc->root){
    doc->root = std::make_unique<Element>();
    doc->root->tag = "html";
    auto b = std::make_unique<Element>(); b->tag="body";
    b->parent = doc->root.get();
    doc->root->children.push_back(std::move(b));
  }
  return doc;
}

} // namespace jp
