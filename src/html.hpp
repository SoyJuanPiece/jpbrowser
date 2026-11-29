// html.hpp — DOM + parser HTML (tokenizer + construcción de árbol) desde cero
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <functional>
#include <map>

namespace jp {

struct Element;

struct Node {
  enum Type { ElementNode, TextNode, CommentNode, DoctypeNode };
  Type type = ElementNode;
  Node* parent = nullptr;
  std::vector<std::unique_ptr<Node>> children;
  // texto / comentario / doctype
  std::string data;
  // elemento
  Element* el = nullptr; // apunta al Element si type==ElementNode (almacenado aquí abajo)

  virtual ~Node() = default; // Element se almacena como unique_ptr<Node>
  Node* first_child() const { return children.empty()?nullptr:children[0].get(); }
  Node* next_sibling() const {
    if(!parent) return nullptr;
    for(size_t i=0;i<parent->children.size();i++)
      if(parent->children[i].get()==this)
        return i+1<parent->children.size()?parent->children[i+1].get():nullptr;
    return nullptr;
  }
  void append(std::unique_ptr<Node> n){ n->parent=this; children.push_back(std::move(n)); }
};

struct Element : Node {
  std::string tag;                       // minúsculas
  std::vector<std::pair<std::string,std::string>> attrs;

  Element(){ type = ElementNode; el = this; }

  std::string attr(std::string_view name) const {
    for(auto& [k,v] : attrs) if(k==name) return v;
    return "";
  }
  bool has_attr(std::string_view name) const {
    for(auto& [k,v] : attrs) if(k==name) return true;
    return false;
  }
  void set_attr(const std::string& k, const std::string& v){
    for(auto& [kk,vv] : attrs) if(kk==k){ vv=v; return; }
    attrs.push_back({k,v});
  }
  bool has_class(std::string_view cls) const {
    std::string c = attr("class");  // attr() devuelve por valor
    size_t i=0;
    while(i < c.size()){
      while(i<c.size() && (c[i]==' '||c[i]=='\t'||c[i]=='\n'||c[i]=='\r')) i++;
      size_t j=i;
      while(j<c.size() && c[j]!=' '&&c[j]!='\t'&&c[j]!='\n'&&c[j]!='\r') j++;
      if(j>i && c.substr(i,j-i)==cls) return true;
      i=j;
    }
    return false;
  }
};

struct Document {
  std::unique_ptr<Element> root;   // <html> sintético si falta
  std::string base_url;
  std::string title;
  std::string charset = "utf-8";

  Element* document_element() const { return root.get(); }
  Element* body() const;
  Element* head() const;

  // recorrido
  void for_each(const std::function<void(Element*)>& fn) const;
  // busca primera etiqueta
  Element* query_tag(std::string_view tag) const;
  // todos los <link rel=stylesheet href>
  std::vector<std::string> stylesheets() const;
  std::vector<Element*> query_all(std::string_view tag) const;
};

// Parsea HTML a documento. Robusto: recupera de tags mal cerrados.
std::unique_ptr<Document> parse_html(std::string_view html, const std::string& base_url);

// Escapa texto
std::string escape_text(std::string_view s);

} // namespace jp
