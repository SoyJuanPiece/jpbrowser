// netcompat.hpp — abstracción de sockets: POSIX (Linux/macOS) vs Winsock2 (Windows)
// Expone: jpnet::init, closesock, wait_io, set_nonblock, connect_in_progress,
//         so_error, rcv_timeout y la macro JP_NOSIGNAL.
#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <sys/types.h>   // ssize_t (mingw-w64)

#ifndef MSG_NOSIGNAL      // Windows no tiene SIGPIPE
#define MSG_NOSIGNAL 0
#endif
#define JP_NOSIGNAL MSG_NOSIGNAL

namespace jpnet {

// inicialización lazy de Winsock (una sola vez, segura entre hilos:
// la inicialización de un static local lo es desde C++11)
inline void init(){
  static const bool done = []{
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    return true;
  }();
  (void)done;
}

inline void closesock(int fd){ closesocket((SOCKET)fd); }

// espera a que fd esté listo (POLLOUT/POLLIN...); true si los eventos llegaron
inline bool wait_io(int fd, short events, int timeout_ms){
  if(fd < 0) return false;
  pollfd p{};
  p.fd = (SOCKET)fd;
  p.events = events;
  p.revents = 0;
  int r = WSAPoll(&p, 1, timeout_ms);
  return r > 0 && (p.revents & events);
}

inline void set_nonblock(int fd, bool on){
  u_long mode = on ? 1 : 0;
  ioctlsocket((SOCKET)fd, FIONBIO, &mode);
}

// tras un connect() con error: ¿está en progreso (esperar writable)?
inline bool connect_in_progress(){
  int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}

inline bool so_error(int fd, int& err_out){
  int err = 0;
  int el = (int)sizeof err;
  if(getsockopt((SOCKET)fd, SOL_SOCKET, SO_ERROR, (char*)&err, &el) != 0) return false;
  err_out = err;
  return true;
}

// timeout de lectura por socket (Windows: DWORD en milisegundos)
inline void rcv_timeout(int fd, int ms){
  DWORD tv = (DWORD)ms;
  setsockopt((SOCKET)fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, (int)sizeof tv);
}

} // namespace jpnet

#else // ---------------- POSIX (Linux, macOS) ----------------

#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <cerrno>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define JP_NOSIGNAL MSG_NOSIGNAL

namespace jpnet {

inline void init(){}

inline void closesock(int fd){ ::close(fd); }

inline bool wait_io(int fd, short events, int timeout_ms){
  if(fd < 0) return false;
  struct pollfd p{fd, events, 0};
  int r = poll(&p, 1, timeout_ms);
  return r > 0 && (p.revents & events);
}

inline void set_nonblock(int fd, bool on){
  int fl = fcntl(fd, F_GETFL, 0);
  if(on) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
  else   fcntl(fd, F_SETFL, fl);
}

inline bool connect_in_progress(){
  return errno == EINPROGRESS;
}

inline bool so_error(int fd, int& err_out){
  socklen_t el = sizeof err_out;
  if(getsockopt(fd, SOL_SOCKET, SO_ERROR, &err_out, &el) != 0) return false;
  return true;
}

inline void rcv_timeout(int fd, int ms){
  struct timeval tv{ms / 1000, (ms % 1000) * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

} // namespace jpnet

#endif
