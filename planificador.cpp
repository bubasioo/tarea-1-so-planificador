// planificador dieciochero
// tarea 1 so
//
// compilar: g++ -Wall -Wextra -std=c++17 planificador.cpp -o planificador -lpthread
// ejecutar: ./planificador plan.txt K
//

// OJALDRE: no se usan hilos, todo con fork, pipe y poll

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <errno.h>

#include <cstring>
#include <cstdlib>
#include <ctime>
#include <cctype>
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <unordered_map>
#include <queue>
#include <algorithm>
#include <time.h>

using namespace std;

// estados posibles de una actividad
enum estado_t {
    pendiente,      // aun no arranca
    en_ejecucion,   // tiene proceso corriendo
    terminada,      // ok
    fallada,        // el proceso murio con error
    abortada        // no se ejecuto porque un ancestro fallo
};

struct actividad {
    string id;
    string nombre;
    int tiempo_ms = 0;

    vector<string> dep_ids;
    vector<int> deps;
    vector<int> dependientes;

    int faltan = 0;             // cuantas deps faltan por terminar
    vector<string> mensajes;    // mensajes que le llegan de las deps
    estado_t estado = pendiente;
};

// para leer el archivo antes de resolver referencias
struct raw_act {
    string id;
    string nombre;
    int tiempo_ms = 0;
    vector<string> dep_ids;
};

// proceso hijo que esta corriendo ahora mismo
struct proc_info {
    int idx;
    int fd;
    pid_t pid;
};

// flag para ctrl+c
volatile sig_atomic_t hay_sigint = 0;

void handler_sigint(int) {
    hay_sigint = 1;
}

// saca espacios de los costados
string trim(const string& s) {
    size_t ini = 0;
    size_t fin = s.size();
    while (ini < fin && isspace((unsigned char)s[ini])) ini++;
    while (fin > ini && isspace((unsigned char)s[fin - 1])) fin--;
    return s.substr(ini, fin - ini);
}

// separa por ':'
// ojo: puede quedar primer campo vacio si la linea empieza con ':'
vector<string> split_colon(const string& s) {
    vector<string> out;
    string cur;
    for (char c : s) {
        if (c == ':') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

vector<string> split_coma(const string& s) {
    vector<string> out;
    string cur;
    for (char c : s) {
        if (c == ',') {
            string t = trim(cur);
            if (!t.empty()) out.push_back(t);
            cur.clear();
        } else {
            cur += c;
        }
    }
    string t = trim(cur);
    if (!t.empty()) out.push_back(t);
    return out;
}

// lee plan.txt
// si falta tiempo -> random 100-5000
// si falta id -> usa el numero de linea de datos (1, 2, 3...)
bool leer_plan(const string& path, vector<actividad>& acts) {
    ifstream in(path.c_str());
    if (!in.is_open()) {
        cerr << "no pude abrir " << path << "\n";
        return false;
    }

    vector<raw_act> raw;
    string linea;
    int contador = 0;

    while (getline(in, linea)) {
        string l = trim(linea);
        if (l.empty()) continue;
        if (l[0] == '#') continue;

        vector<string> campos = split_colon(linea);
        if (campos.size() < 4) {
            cerr << "linea con formato raro: " << linea << "\n";
            return false;
        }

        contador++;

        raw_act r;
        string id_txt = trim(campos[0]);
        r.id = id_txt.empty() ? to_string(contador) : id_txt;
        r.nombre = trim(campos[1]);

        string t_txt = trim(campos[2]);
        if (t_txt.empty()) {
            r.tiempo_ms = 100 + (rand() % 4901);
        } else {
            try {
                r.tiempo_ms = stoi(t_txt);
            } catch (...) {
                // si no es numero, mejor random que crashear
                r.tiempo_ms = 100 + (rand() % 4901);
            }
        }
        if (r.tiempo_ms < 0) r.tiempo_ms = 0;

        r.dep_ids = split_coma(trim(campos[3]));
        raw.push_back(r);
    }

    if (raw.empty()) {
        cerr << "plan vacio\n";
        return false;
    }

    unordered_map<string, int> por_id;
    for (int i = 0; i < (int)raw.size(); i++) {
        if (por_id.count(raw[i].id)) {
            cerr << "id repetido: " << raw[i].id << "\n";
            return false;
        }
        por_id[raw[i].id] = i;
    }

    acts.resize(raw.size());
    for (int i = 0; i < (int)raw.size(); i++) {
        acts[i].id = raw[i].id;
        acts[i].nombre = raw[i].nombre;
        acts[i].tiempo_ms = raw[i].tiempo_ms;
        acts[i].dep_ids = raw[i].dep_ids;
        acts[i].estado = pendiente;
    }

    // resolver dependencias
    // TODO: esto no detecta ciclos, si hay ciclo el programa se cuelga
    // (lo dejo anotado, no alcance a hacerlo)
    for (int i = 0; i < (int)acts.size(); i++) {
        for (const string& dep_txt : acts[i].dep_ids) {
            auto it = por_id.find(dep_txt);
            if (it == por_id.end()) {
                cerr << "dep que no existe: " << dep_txt << "\n";
                return false;
            }
            int d = it->second;
            acts[i].deps.push_back(d);
            acts[d].dependientes.push_back(i);
            acts[i].faltan++;
        }
    }

    return true;
}

// marca toda una rama como abortada (la que depende del nodo que arranca aca)
// uso pila para no recursionar, en 10000 actividades la recursion podria explotar
void abortar_rama(vector<actividad>& acts, int inicio, int& abortadas) {
    vector<int> pila;
    pila.push_back(inicio);
    while (!pila.empty()) {
        int u = pila.back();
        pila.pop_back();
        if (acts[u].estado == pendiente) {
            acts[u].estado = abortada;
            abortadas++;
        }
        for (int v : acts[u].dependientes) {
            if (acts[v].estado == pendiente) {
                pila.push_back(v);
            }
        }
    }
}

// el nodo falla y se aborta solo su rama
// no tocamos las otras ramas del plan
void fallar_nodo(vector<actividad>& acts, int idx, int& falladas, int& abortadas) {
    if (acts[idx].estado != fallada) {
        acts[idx].estado = fallada;
        falladas++;
    }
    for (int v : acts[idx].dependientes) {
        abortar_rama(acts, v, abortadas);
    }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        cerr << "uso: ./planificador plan.txt K\n";
        return 1;
    }

    string archivo = argv[1];
    int k = atoi(argv[2]);
    if (k <= 0) {
        cerr << "K tiene que ser > 0\n";
        return 1;
    }

    srand((unsigned)time(nullptr));

    vector<actividad> acts;
    if (!leer_plan(archivo, acts)) {
        return 1;
    }

    // si un hijo cierra pipe antes de tiempo, no queremos morir
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handler_sigint);

    int total = acts.size();
    int ok_count = 0;
    int fail_count = 0;
    int abort_count = 0;

    queue<int> cola_listos;
    for (int i = 0; i < total; i++) {
        if (acts[i].faltan == 0) cola_listos.push(i);
    }

    vector<proc_info> procs;

    // lambda para lanzar una actividad
    // devuelve true si logro forkear
    auto lanzar = [&](int idx) -> bool {
        int p_in[2], p_out[2];
        if (pipe(p_in) < 0) return false;
        if (pipe(p_out) < 0) {
            close(p_in[0]); close(p_in[1]);
            return false;
        }

        pid_t pid = fork();
        if (pid < 0) {
            close(p_in[0]); close(p_in[1]);
            close(p_out[0]); close(p_out[1]);
            return false;
        }

        if (pid == 0) {
            // hijo
            signal(SIGINT, SIG_DFL);

            close(p_in[1]);
            close(p_out[0]);
            dup2(p_in[0], 0);
            dup2(p_out[1], 1);
            if (p_in[0] != 0) close(p_in[0]);
            if (p_out[1] != 1) close(p_out[1]);

            // chupar todos los mensajes de las deps hasta eof
            char buf[4096];
            while (read(0, buf, sizeof(buf)) > 0) {
                // nada, solo consumir
            }

            // para probar el aislamiento de errores:
            // descomentar la siguiente linea y poner el id de la actividad
            // que quieran que falle. no tocar si no quieren probar.
            // if (acts[idx].id == "4") { write(1, "err\n", 4); _exit(1); }

            int ms = acts[idx].tiempo_ms;
            if (ms < 0) ms = 0;
            timespec ts;
            ts.tv_sec = ms / 1000;
            ts.tv_nsec = (long)(ms % 1000) * 1000000L;
            while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
                // si lo despiertan, reintentar
            }

            string m = "ok:" + acts[idx].id + "\n";
            write(1, m.c_str(), m.size());
            _exit(0);
        }

        // padre
        close(p_in[0]);
        close(p_out[1]);

        for (const string& m : acts[idx].mensajes) {
            const char* p = m.c_str();
            size_t rest = m.size();
            while (rest > 0) {
                ssize_t w = write(p_in[1], p, rest);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                p += w;
                rest -= (size_t)w;
            }
        }
        close(p_in[1]);

        acts[idx].estado = en_ejecucion;
        procs.push_back({idx, p_out[0], pid});
        return true;
    };

    // loop principal del planificador
    while (!hay_sigint) {
        // lanzar todo lo que se pueda hasta llegar a k
        while ((int)procs.size() < k && !cola_listos.empty()) {
            int idx = cola_listos.front();
            cola_listos.pop();
            if (acts[idx].estado != pendiente) continue;
            if (acts[idx].faltan != 0) continue;

            if (!lanzar(idx)) {
                fallar_nodo(acts, idx, fail_count, abort_count);
            }
            if (hay_sigint) break;
        }

        if (hay_sigint) break;

        if (procs.empty()) {
            if (cola_listos.empty()) break;
            continue;
        }

        // poll para no busy-waitear
        vector<pollfd> pfds(procs.size());
        for (int i = 0; i < (int)procs.size(); i++) {
            pfds[i].fd = procs[i].fd;
            pfds[i].events = POLLIN;
            pfds[i].revents = 0;
        }

        int pr = poll(pfds.data(), pfds.size(), -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            cerr << "poll fallo\n";
            break;
        }
        if (hay_sigint) break;

        vector<int> a_sacar;

        for (int i = 0; i < (int)procs.size(); i++) {
            if ((pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) continue;

            char buf[256];
            ssize_t n = read(procs[i].fd, buf, sizeof(buf) - 1);

            string msg;
            bool ok = false;
            if (n > 0) {
                buf[n] = '\0';
                msg = buf;
                if (msg.rfind("ok:", 0) == 0) ok = true;
            }

            int status = 0;
            waitpid(procs[i].pid, &status, 0);
            close(procs[i].fd);

            int which = procs[i].idx;

            if (ok && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                acts[which].estado = terminada;
                ok_count++;

                // avisarle a los que dependen de mi
                for (int v : acts[which].dependientes) {
                    if (acts[v].estado != pendiente) continue;
                    acts[v].mensajes.push_back(msg);
                    acts[v].faltan--;
                    if (acts[v].faltan == 0) {
                        cola_listos.push(v);
                    }
                }
            } else {
                fallar_nodo(acts, which, fail_count, abort_count);
            }

            a_sacar.push_back(i);
        }

        // sacar los que ya terminaron
        for (int i = (int)a_sacar.size() - 1; i >= 0; i--) {
            procs.erase(procs.begin() + a_sacar[i]);
        }
    }

    // si llego ctrl+c, matar lo que quede
    if (hay_sigint) {
        for (auto& p : procs) {
            kill(p.pid, SIGTERM);
            close(p.fd);
        }
        for (auto& p : procs) {
            waitpid(p.pid, nullptr, 0);
        }
        cout << "abortado por sigint\n";
        return 130;
    }

    if (ok_count == total) {
        cout << "plan completado ok\n";
    } else {
        cout << "plan terminado con fallas o abortos\n";
    }

    return 0;
}