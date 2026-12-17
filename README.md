# planificador dieciochero - tarea 1

trabajo de sistemas operativos udp, fernando rojas

## que hace el programa

el programa lee un archivo plan.txt que describe un dag de actividades. Cada actividad tiene un id, un nombre, un tiempo en milisegundos y una lista de dependencias. El planificador corre cada actividad en un proceso hijo que creo con fork, y como maximo deja k procesos corriendo al mismo tiempo. Cuando una actividad termina, le pasa un mensaje a sus dependientes por un pipe. Si una actividad falla se aborta solo la rama que dependia de esa actividad, no todo el plan. Y si llega sigint (ctrl+c) se aborta todo y se matan los hijos.

## como compilar

```bash
g++ -Wall -Wextra -std=c++17 planificador.cpp -o planificador -lpthread
```

el flag de lpthread esta porque la rubrica lo pide, pero el codigo no usa hilos ni nada de sincronizacion de hilos. Todo es fork, pipe, poll, waitpid, signal y kill.

## como ejecutar

```bash
./planificador plan.txt k
```

k es el maximo de procesos de actividad que pueden estar corriendo al mismo tiempo. Si k es menor o igual a cero el programa sale con error y no hace nada.

las salidas posibles son tres. `plan completado ok` si todas las actividades terminaron bien. `plan terminado con fallas o abortos` si alguna actividad fallo o alguna rama se aborto. Y `abortado por sigint` si llego ctrl+c, en cuyo caso el programa sale con codigo 130.

## sobre el formato del plan.txt

cada linea del archivo tiene el formato `id : nombre : tiempo : dependencias`. Si el tiempo viene vacio se asigna un valor random entre 100 y 5000 ms. Si el id viene vacio se usa el numero de linea de datos (la primera linea de datos es id 1, la segunda es id 2, y asi). Esto es intencional para poder usar el ejemplo del enunciado tal cual, que trae dependencias tipo "1, 2" sin id explicito.

las lineas vacias y las que empiezan con # se ignoran. Si una linea tiene menos de 4 campos se informa error y el programa sale. Si hay un id repetido o una dependencia que no existe en el archivo tambien se informa error y el programa sale.

## las funciones que hice

### trim

saca los espacios del inicio y del final de un string. La uso cuando leo cada linea del plan y tambien al limpiar los ids de dependencias.

### split_colon

separa una linea por el caracter : y mantiene los campos vacios a proposito porque el formato permite id vacio. Las lineas del ejemplo empiezan con : entonces el primer campo queda vacio y eso esta bien.

### split_coma

separa la lista de dependencias por comas y les limpia los espacios a cada id. Si un campo queda vacio lo descarta.

### leer_plan

es la que lee el archivo entero. Va leyendo linea por linea, saca id, nombre, tiempo y dependencias, aplica el random si falta tiempo y el id implicito si falta id. Cuando termina de leer resuelve las referencias entre ids y arma el grafo, o sea deja guardadas las dependencias de cada nodo, la lista de dependientes de cada nodo y un contador de cuantas dependencias le faltan por terminar. Si encuentra algo raro como id repetido o dependencia inexistente retorna error.

### abortar_rama

dado un nodo, recorre todos sus dependientes y los dependientes de esos y los de esos, marcandolos como abortados. Uso una pila en vez de recursion porque con 10000 actividades una recursion profunda podria reventar el stack. Solo marca nodos que esten pendientes, no toca nodos que ya terminaron o que estan en ejecucion.

### fallar_nodo

marca un nodo como fallado y llama a abortar_rama sobre cada dependiente suyo. Asi se aisla el error y solo se aborta la rama que dependia del nodo que fallo. Las otras ramas del plan siguen su curso.

### handler_sigint

es el que se ejecuta cuando llega sigint. Solo prende un flag global llamado hay_sigint. No hace nada mas porque desde un handler de senal no es seguro llamar funciones complejas. El loop principal revisa ese flag y se encarga de matar a los hijos y salir.

### lanzar

es un lambda dentro de main porque captura muchas cosas. Crea dos pipes por actividad, uno de entrada y uno de salida, y hace fork. En el hijo restaura sigint a su comportamiento por defecto, cierra los extremos de pipe que no usa, redirige stdin al pipe de entrada y stdout al pipe de salida con dup2, lee y consume todos los mensajes de dependencias hasta eof, simula la duracion de la actividad con nanosleep, escribe un mensaje acotado ok:id por el pipe de salida y termina con _exit(0). En el padre cierra los extremos que no usa, escribe los mensajes de las dependencias en el pipe de entrada del hijo, cierra el pipe de entrada para que el hijo vea eof, marca la actividad como en ejecucion y guarda indice, fd de salida y pid en el vector procs. Si pipe o fork fallan, lanzar devuelve false y el nodo se marca como fallado.

### main

es el orquestador. Lee el plan, inicializa las estructuras, instala los handlers de senal y arma una cola de listos con todas las actividades que no tienen dependencias pendientes. Despues entra en un loop principal. En cada vuelta lanza tantas actividades como permita k. Si no hay procesos corriendo y la cola esta vacia termina. Espera con poll a que algun hijo tenga datos en su pipe de salida. Lee el mensaje ok:id. Hace waitpid para recoger al hijo. Si el hijo termino bien y mando un ok valido, marca la actividad como terminada y actualiza a sus dependientes, o sea les agrega el mensaje, les descuenta una dependencia y si ya no les faltan dependencias los encola. Si el hijo termino mal o no mando un mensaje valido llama a fallar_nodo. Y va sacando de procs a los que ya terminaron. Si en algun momento hay_sigint esta prendido sale del loop, mata a todos los hijos con kill SIGTERM, espera con waitpid, imprime el mensaje y sale con codigo 130.

## por que hice las cosas asi

use fork y no hilos porque la rubrica prohibe explicitamente el uso de threads. Ademas cada actividad queda en un proceso independiente, y si un hijo muere el padre sigue vivo y puede aislar el error sin caerse.

el padre es el unico que modifica el estado del dag. Los hijos heredan una copia del vector de actividades pero no lo usan para modificar el estado global, solo leen su propio tiempo e id. El padre es el que lleva los estados, la cola de listos y el vector de procesos. Como solo el padre toca esas estructuras no hay condiciones de carrera sobre el dag.

sobre los pipes, uso dos por cada hijo. Uno de entrada para que el padre le pase al hijo los mensajes de sus dependencias y uno de salida para que el hijo le avise al padre que termino con un mensaje ok:id. Asi el paso de mensajes es explicito y no dependo de memoria compartida ni de archivos temporales.

para la espera uso poll y no busy-waiting. El padre se duerme hasta que algun hijo tenga datos disponibles en su pipe de salida. No hago un while girando ni uso sleep en un ciclo, esto ahorra cpu y permite manejar planes grandes sin quemar la maquina.

el aislamiento de errores lo hice por rama. Si un hijo termina con exit code distinto de cero o no manda un ok valido, la actividad se marca como fallada y se aborta solo su rama de dependientes. Las actividades que no dependen de ella no se tocan. Asi un fallo interno no cierra todo el simulador.

el sigint lo manejo con un flag. El handler solo prende hay_sigint, y el loop principal revisa ese flag, mata a los hijos que sigan con kill SIGTERM, espera con waitpid y sale con codigo 130. No hago llamadas complejas dentro del handler.

los ids implicitos y el tiempo random los puse porque el formato del enunciado permite que el id venga vacio y el tiempo tambien. Si el id viene vacio uso el numero de linea de datos, y si el tiempo viene vacio le asigno un valor entre 100 y 5000 ms. Asi puedo usar el ejemplo del enunciado tal cual sin tener que cambiarle los ids.

abortar_rama lo hice iterativo con pila en vez de recursion. Con hasta 10000 actividades una recursion profunda podria reventar el stack y la version iterativa evita ese problema.

los mensajes que manda cada hijo son chicos, ok:id o err en caso de falla. El hijo ademas consume todos los mensajes de dependencias que le llegan por stdin antes de simular, para que el pipe de entrada no se llene.

## manejo de errores y sigint

si pipe o fork fallan la actividad se marca como fallada y se aborta su rama. Si un hijo termina con exit code distinto de cero se marca como fallada y se aborta su rama. Si un hijo no manda un mensaje ok valido se trata como falla. Si llega sigint se matan todos los hijos con SIGTERM, se espera con waitpid y el programa sale con codigo 130. En el padre ignoro SIGPIPE para no morir si un hijo cierra su pipe antes de tiempo. En el hijo restauro SIGINT a su comportamiento por defecto.

## como probe

el plan de ejemplo del enunciado esta en plan.txt y es este:

```txt
: prender_carbon : 500 :
: comprar_carne : 1200 :
: comprar_pan : 300 :
: asar_longaniza : 800 : 1, 2
: armar_choripan : 250 : 3, 4
: servir_mesa : 100 : 5
```

para probar concurrencia corri el mismo plan con distintos k:

```bash
time ./planificador plan.txt 1
time ./planificador plan.txt 3
time ./planificador plan.txt 10
```

para probar sigint corri el plan con un k bajo y aprete ctrl+c. El programa imprime abortado por sigint y sale con codigo 130.

para probar el aislamiento de errores descomente la linea que esta comentada dentro del hijo en el codigo:

```cpp
// if (acts[idx].id == "4") { write(1, "err\n", 4); _exit(1); }
```

la descomente, compile de nuevo y corri el plan. Cuando el id 4 falla se aborta solo su rama dependiente que son el 5 y el 6 en el plan de ejemplo, y las actividades 1, 2 y 3 terminan ok.

para probar carga arme un plan en cadena de 1000 actividades y lo corri con k razonable. Tardo lo esperado y no se cayo.

## cosas que no alcance a hacer

no detecto ciclos en el dag. Si el plan tiene un ciclo el programa se queda esperando para siempre porque el contador faltan nunca llega a cero. Esto quedo anotado como TODO en el codigo. Tampoco valido el formato de plan.txt de forma exhaustiva, si una linea viene muy rara tiro error y salgo. Y los mensajes que paso por los pipes son chicos pero no hay un limite explicito de tamano para los mensajes de dependencias.