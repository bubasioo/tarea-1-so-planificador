# planificador dieciochero - tarea 1

trabajo de sistemas operativos, udp.
fernando rojas

## que hace

lee un archivo `plan.txt` que describe un dag de actividades, y las ejecuta
en procesos separados respetando un tope `K` de concurrencia.

## como compilar

```bash
g++ -Wall -Wextra -std=c++17 planificador.cpp -o planificador -lpthread