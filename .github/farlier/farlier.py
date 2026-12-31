#!/usr/bin/env python3
"""Lee el farlier.toml de un proyecto y lo despliega. Solo biblioteca estándar (Python 3.11 o posterior).

En tu equipo, desde la carpeta del proyecto:
    farlier.py comprobar             valida farlier.toml y dice qué se desplegaría en dev y en prod
    farlier.py adoptar [--publico]   prepara el proyecto: farlier.toml, el workflow y fuera los antiguos

En GitHub Actions:
    farlier.py desplegar             construye y despliega lo que ha cambiado
    farlier.py preparar              deja en construir.sh cómo se compila un programa para SISTEMA
    farlier.py recoger               junta los paquetes que ha dejado la compilación
    farlier.py publicar              crea la versión en GitHub con esos paquetes

Todos los campos: plataforma/README.md
"""
import fnmatch
import glob
import json
import os
import pathlib
import re
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import tomllib

AQUI = pathlib.Path(__file__).resolve().parent
REGISTRO = "registry.farlier.org"
REAL = "farlier.org"  # con otro dominio base, es una prueba: se aplican las tablas `temporal`
CATALOGO = f"{REGISTRO}/backend/farlier-heart-catalogo"
GRUPOS = ("Servicios web", "APIs", "MCPs", "Farlier")
SISTEMAS = {  # sistema: (máquina de GitHub, clave en [construir])
    "linux-x86_64": ("ubuntu-22.04", "linux"), "linux-aarch64": ("ubuntu-22.04-arm", "linux"),
    "darwin-arm64": ("macos-15", "macos"), "darwin-x86_64": ("macos-15-intel", "macos"),
    "windows-x86_64": ("windows-2022", "windows"), "windows-arm64": ("windows-11-arm", "windows"),
}
SECRETOS_BASE = ("REGISTRY_USER", "REGISTRY_PASSWORD", "VPS_HOST", "VPS_USER", "VPS_SSH_KEY")

texto, lista, tabla, entero, logico = str, list, dict, int, bool
PROYECTO = {"nombre": texto, "titulo": texto, "resumen": texto, "grupo": texto, "publico": logico, "version": texto, "probar": texto,
            "plataforma": tabla, "servicios": tabla, "programas": tabla}
SERVICIO = {
    "titulo": texto, "resumen": texto, "grupo": texto, "publico": logico,
    "dominio": (texto, lista), "redirige_desde": (texto, lista), "puerto": entero, "salud": texto, "panel": texto,
    "imagen": texto, "dockerfile": texto, "contexto": texto, "argumentos": tabla, "version_de": texto, "rutas": lista,
    "memoria": texto, "espera": entero, "red": texto, "volumenes": lista, "copias": entero, "copia_sin": lista, "datos_nuevos": logico,
    "variables": tabla, "secretos": lista, "fichero_env": texto, "opciones": lista, "sustituye": lista, "arranca": logico,
    "dev": tabla, "temporal": tabla,
}
PROGRAMA = {"titulo": texto, "resumen": texto, "publico": logico, "tipo": texto, "sistemas": lista, "publicar": logico,
            "paquetes": texto, "version_de": texto, "msys2": texto, "construir": tabla}
NOMBRE = r"[a-z][a-z0-9]*(-[a-z0-9]+)*"
DOMINIO = r"[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+"


class Fallo(Exception):
    """Un error que la persona puede corregir. Se muestra sin traza."""


# ---------- leer y validar ----------

def en_lista(v):
    return [v] if isinstance(v, str) else list(v or [])


def tipos(donde, datos, esquema):
    for campo, valor in datos.items():
        clase = esquema.get(campo)
        if clase is None:
            parecido = next((c for c in esquema if c[:4] == campo[:4]), None)
            raise Fallo(f"{donde}: no existe el campo `{campo}`" + (f". ¿Querías decir `{parecido}`?" if parecido else ""))
        if not isinstance(valor, clase) or (clase is entero and isinstance(valor, bool)):
            raise Fallo(f"{donde}: `{campo}` no es del tipo correcto")
        if clase in (lista, (texto, lista)) and not all(isinstance(x, str) for x in en_lista(valor)):
            raise Fallo(f"{donde}: `{campo}` debe ser una lista de textos")


def mezclar(base, encima):
    """Las tablas se combinan; lo demás se sustituye."""
    r = dict(base)
    for k, v in encima.items():
        r[k] = {**r.get(k, {}), **v} if isinstance(v, dict) else v
    return r


def base_plataforma():
    """El dominio de farlier. Está en el farlier.toml de farlier-heart, o en base.txt si esto es una copia."""
    copia = AQUI / "base.txt"
    if copia.exists():
        base = copia.read_text(encoding="utf-8").strip()
    else:
        ruta = AQUI.parent / "farlier.toml"
        base = tomllib.loads(ruta.read_text(encoding="utf-8")).get("plataforma", {}).get("base", "")
    if not re.fullmatch(DOMINIO, base):
        raise Fallo("[plataforma] base debe ser un dominio, sin https:// ni barra")
    return base


def version_de(carpeta, fichero=""):
    for f in [fichero] if fichero else ["VERSION", "package.json", "pyproject.toml", "pom.xml", "CMakeLists.txt"]:
        ruta = pathlib.Path(carpeta) / f
        if not ruta.is_file():
            continue
        t = ruta.read_text(encoding="utf-8")
        if ruta.name.endswith(".json"):
            v = json.loads(t).get("version")
        elif ruta.name.endswith(".toml"):
            d = tomllib.loads(t)
            v = d.get("project", {}).get("version") or d.get("tool", {}).get("poetry", {}).get("version") or d.get("package", {}).get("version")
        elif ruta.name == "pom.xml":
            m = re.search(r"<version>([^<]+)</version>", t.split("</parent>", 1)[-1])
            v = m and m[1].strip()
        elif ruta.name == "CMakeLists.txt":
            m = re.search(r"project\s*\([^)]*?VERSION\s+([0-9.]+)", t)
            v = m and m[1]
        else:
            v = t.strip()
        if v and re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,100}", v):
            return v
    raise Fallo(f"no encuentro la versión{' en ' + fichero if fichero else ''}. Pon un fichero VERSION, o `version` en farlier.toml")


def cargar(carpeta=".", entorno="prod", base=None):
    """El proyecto con todo resuelto para un entorno: dev o prod."""
    ruta = pathlib.Path(carpeta) / "farlier.toml"
    if not ruta.is_file():
        raise Fallo("no hay farlier.toml en esta carpeta")
    try:
        p = tomllib.loads(ruta.read_text(encoding="utf-8"))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as e:
        raise Fallo(f"farlier.toml no se entiende: {e}") from None
    tipos("farlier.toml", p, PROYECTO)
    if not re.fullmatch(NOMBRE, p.get("nombre", "")):
        raise Fallo("farlier.toml: `nombre` es obligatorio, en minúsculas, con números y guiones")
    if not p.get("servicios") and not p.get("programas"):
        raise Fallo("farlier.toml: falta al menos un [servicios.NOMBRE] o un [programas.NOMBRE]")
    base = base or base_plataforma()
    dev = entorno == "dev"
    huecos = {"base": base, "nombre": "", "entorno": entorno, "sufijo": "-dev" if dev else "", "prefijo": "dev." if dev else ""}

    def rellenar(v, donde):
        if isinstance(v, str):
            for k, x in huecos.items():
                v = v.replace("{" + k + "}", x)
            m = re.search(r"\{[a-z_]+\}", v)
            if m:
                raise Fallo(f"{donde}: no conozco {m[0]}. Valen: " + ", ".join("{" + k + "}" for k in huecos))
            return v
        if isinstance(v, list):
            return [rellenar(x, donde) for x in v]
        if isinstance(v, dict):
            return {k: rellenar(x, donde) for k, x in v.items()}
        return v

    servicios = []
    for nombre, crudo in p.get("servicios", {}).items():
        donde = f"[servicios.{nombre}]"
        if not isinstance(crudo, dict) or not re.fullmatch(NOMBRE, nombre):
            raise Fallo(f"{donde}: el nombre va en minúsculas, con números y guiones")
        s = {k: v for k, v in crudo.items() if k not in ("dev", "temporal")}
        tipos(donde, crudo, SERVICIO)
        for capa, aplica in (("dev", dev), ("temporal", base != REAL)):
            tipos(f"[servicios.{nombre}.{capa}]", crudo.get(capa, {}), {k: v for k, v in SERVICIO.items() if k not in ("dev", "temporal")})
            if aplica:
                s = mezclar(s, crudo.get(capa, {}))
        if dev and "dominio" not in crudo.get("dev", {}) and s.get("dominio"):
            s["dominio"] = "dev." + en_lista(s["dominio"])[0]
        if dev and "redirige_desde" not in crudo.get("dev", {}):
            s["redirige_desde"] = []
        huecos["nombre"] = nombre
        s = rellenar(s, donde)
        s = {"titulo": p.get("titulo", nombre), "resumen": p.get("resumen", ""), "grupo": p.get("grupo", GRUPOS[0]), "publico": p.get("publico", False),
             "puerto": 8080, "salud": "/health", "panel": "", "imagen": f"servicios/{nombre}", "dockerfile": "Dockerfile", "contexto": ".",
             "argumentos": {}, "version_de": "", "rutas": [], "memoria": "256m", "espera": 60, "red": "", "volumenes": [], "copias": 3, "copia_sin": [], "datos_nuevos": False, "variables": {},
             "secretos": [], "fichero_env": "", "opciones": [], "sustituye": [], "arranca": True, **s}
        s["dominio"], s["redirige_desde"] = en_lista(s.get("dominio")), en_lista(s.get("redirige_desde"))
        s["nombre"], s["contenedor"] = nombre, nombre + huecos["sufijo"]
        s["version"] = p.get("version") or version_de(carpeta, s["version_de"])
        s["ref"] = f"{REGISTRO}/{s['imagen']}:{'dev' if dev else 'latest'}"
        revisar_servicio(donde, s, carpeta)
        servicios.append(s)

    programas = []
    for nombre, crudo in p.get("programas", {}).items():
        donde = f"[programas.{nombre}]"
        if not isinstance(crudo, dict) or not re.fullmatch(NOMBRE, nombre) or nombre in ("index", "health", "robots"):
            raise Fallo(f"{donde}: el nombre va en minúsculas, con números y guiones")
        tipos(donde, crudo, PROGRAMA)
        g = {"titulo": p.get("titulo", nombre), "resumen": p.get("resumen", ""), "publico": p.get("publico", False),
             "publicar": False, "paquetes": "", "version_de": "", "msys2": "", "construir": {}, "sistemas": [], **crudo, "nombre": nombre}
        if g.get("tipo") not in ("cli", "escritorio"):
            raise Fallo(f"{donde}: `tipo` debe ser cli o escritorio")
        if not g["sistemas"] or not set(g["sistemas"]) <= set(SISTEMAS):
            raise Fallo(f"{donde}: `sistemas` debe tener uno o más de " + ", ".join(SISTEMAS))
        if g["publicar"]:
            faltan = {SISTEMAS[x][1] for x in g["sistemas"]} - set(g["construir"])
            if faltan:
                raise Fallo(f"{donde}: en [programas.{nombre}.construir] falta " + ", ".join(sorted(faltan)))
            if not g["paquetes"]:
                raise Fallo(f"{donde}: `paquetes` dice qué ficheros deja la compilación, por ejemplo build/{nombre}-*")
            if not g["publico"]:
                raise Fallo(f"{donde}: `publicar = true` lo hace descargable por cualquiera: pon también `publico = true`")
        g["version"] = p.get("version") or version_de(carpeta, g["version_de"])
        programas.append(g)
    return {"nombre": p["nombre"], "entorno": entorno, "base": base, "probar": p.get("probar", ""), "servicios": servicios, "programas": programas}


def revisar_servicio(donde, s, carpeta):
    def exige(condicion, mensaje):
        if not condicion:
            raise Fallo(f"{donde}: {mensaje}")
    exige(s["grupo"] in GRUPOS, "`grupo` debe ser " + ", ".join(GRUPOS))
    for d in s["dominio"] + s["redirige_desde"]:
        exige(re.fullmatch(DOMINIO, d), f"`{d}` no es un dominio. Va sin https:// ni barra")
    exige(s["dominio"] or not s["redirige_desde"], "`redirige_desde` necesita un `dominio`")
    exige(s["dominio"] or s["red"] or not s["arranca"], "necesita `dominio` (salida pública) o `red` (solo interno)")
    exige(0 < s["puerto"] < 65536, "`puerto` no es válido")
    exige(5 <= s["espera"] <= 540, "`espera` va de 5 a 540 segundos")
    exige(re.fullmatch(r"/[A-Za-z0-9/_.-]*", s["salud"]), "`salud` es una ruta, como /health")
    exige(not s["panel"] or s["panel"].startswith("https://"), "`panel` debe empezar por https://")
    exige(re.fullmatch(r"[a-z0-9]+([._/-][a-z0-9]+)*", s["imagen"]), "`imagen` va en minúsculas, sin registro ni etiqueta")
    exige(re.fullmatch(r"[1-9][0-9]*[mg]", s["memoria"]), "`memoria` es como 256m o 1g")
    exige((pathlib.Path(carpeta) / s["dockerfile"]).is_file(), f"no existe {s['dockerfile']}")
    for v in s["volumenes"]:
        exige(re.fullmatch(r"(/[^:]+|[A-Za-z0-9][A-Za-z0-9_.-]*):/[^:]+(:ro)?", v), f"el volumen `{v}` debe ser nombre:/ruta o nombre:/ruta:ro")
    exige(0 <= s["copias"] <= 50, "`copias` va de 0 a 50")
    for c in s["copia_sin"]:
        exige(re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_./-]*", c), f"`copia_sin`: `{c}` debe ser una carpeta dentro del volumen, como backups")
    for k, v in {**s["variables"], **s["argumentos"]}.items():
        exige(re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", k), f"`{k}` no vale como nombre de variable")
        exige(isinstance(v, (str, int, float)) and "\n" not in str(v), f"`{k}` debe ser un texto de una línea o un número")
        exige(k not in s["secretos"], f"`{k}` está en `variables` y en `secretos`")
    for k in s["secretos"]:
        exige(re.fullmatch(r"[A-Z_][A-Z0-9_]*", k), f"el secreto `{k}` va en mayúsculas, como en GitHub")


def valor_env(v):
    return str(v).lower() if isinstance(v, bool) else str(v)


def fichas(p, repo=""):
    """Lo que enseñan el panel, la portada y las descargas de este proyecto."""
    r = {}
    for s in p["servicios"]:
        if not s["arranca"]:
            continue
        f = {"titulo": s["titulo"], "resumen": s["resumen"], "tipo": "servicio", "grupo": s["grupo"], "publico": s["publico"]}
        if s["dominio"]:
            f["web"] = f"https://{s['dominio'][0]}"
        salud = s["panel"] or (f"https://{s['dominio'][0]}{s['salud']}" if s["dominio"] else "")
        if salud:
            f["salud"] = {p["entorno"]: salud}
        r[s["nombre"]] = f
    for g in p["programas"]:
        r[g["nombre"]] = {"titulo": g["titulo"], "resumen": g["resumen"], "tipo": g["tipo"], "publico": g["publico"], "sistemas": g["sistemas"],
                          "descarga": {"activa": g["publicar"], "repo": repo or "sin/repositorio"}}
    return r


# ---------- lo que se ejecuta en el VPS ----------

COMUNES = r'''
existe() { docker inspect "$1" >/dev/null 2>&1; }
# Lo que está en marcha se aparta sin borrarlo, hasta saber que todo lo nuevo responde.
apartar() {
  existe "$1" || return 0
  docker rm -f "$1-anterior" >/dev/null 2>&1
  if [ "$(docker inspect -f '{{.State.Running}}' "$1")" = true ]; then
    docker stop -t 60 "$1" >/dev/null || return 1  # una base de datos necesita tiempo para cerrarse
    EN_MARCHA="$EN_MARCHA $1"
  fi
  docker rename "$1" "$1-anterior" || return 1
  APARTADOS="$1 $APARTADOS"
}
deshacer() {
  for c in $NUEVOS; do docker rm -f "$c" >/dev/null 2>&1; done
  for c in $APARTADOS; do
    docker rename "$c-anterior" "$c"
    case " $EN_MARCHA " in *" $c "*) docker start "$c" >/dev/null && echo "Vuelve $c" ;; esac
  done
  NUEVOS=""; APARTADOS=""
}
fallo() {
  echo "ERROR: $1 no responde. Últimas líneas:"
  docker logs --tail 50 "$1" 2>&1
  deshacer
  echo "Sigue la versión anterior."
  [ -z "$COPIAS" ] || echo "Datos de justo antes de este despliegue, por si hicieran falta:$COPIAS"
  exit 1
}
# ¿La imagen trae HEALTHCHECK?
se_comprueba_sola() { docker image inspect -f '{{json .Config}}' "$1" | grep -q '"Healthcheck":{"Test":\["CMD'; }
# $1 contenedor, $2 si puede empezar vacío, y el resto, destino=volumen de la configuración nueva.
# Nada se despliega si un volumen con datos dejaría de usarse por una errata.
mismos_datos() {
  existe "$1" || return 0
  viejo="$1"; vacio="$2"; shift 2
  docker inspect -f '{{range .Mounts}}{{if and (eq .Type "volume") .RW}}{{.Destination}}={{.Name}}{{println}}{{end}}{{end}}' "$viejo" > "$T/montajes" || return 1
  while IFS= read -r linea; do
    [ -n "$linea" ] || continue
    destino="${linea%%=*}"; volumen="${linea#*=}"; ahora=""
    for x in "$@"; do [ "${x%%=*}" != "$destino" ] || ahora="${x#*=}"; done
    [ "$ahora" != "$volumen" ] || continue
    if [ -z "$ahora" ]; then
      echo "ERROR: $viejo guarda datos en el volumen $volumen ($destino) y farlier.toml ya no lo usa. No se ha tocado nada."
      echo "Añade a volumenes: \"$volumen:$destino\""
      return 1
    elif docker volume inspect "$ahora" >/dev/null 2>&1; then
      echo "AVISO: $viejo usaba el volumen $volumen y ahora usará $ahora. El anterior se conserva."
    elif [ "$vacio" = no ]; then
      echo "ERROR: $viejo guarda datos en el volumen $volumen y farlier.toml dice $ahora, que no existe: empezaría vacío. No se ha tocado nada."
      echo "Si es una errata, corrígela. Si de verdad quieres empezar de cero: datos_nuevos = true"
      return 1
    fi
  done < "$T/montajes"
}
# $1 volumen, $2 cuántas se guardan, y el resto, lo que no se copia. Con el servicio ya parado.
copiar_datos() {
  docker volume inspect "$1" >/dev/null 2>&1 || return 0
  volumen="$1"; cuantas="$2"; shift 2
  carpeta="$HOME/copias-farlier/auto"
  fichero="$volumen.$(date -u +%Y%m%d-%H%M%S).tgz"
  mkdir -p "$carpeta" || return 1
  if ! docker run --rm --network none -v "$volumen:/datos:ro" -v "$carpeta:/copia" alpine:3 sh -c '
    umask 077; f="/copia/$1"; de="$2"; shift 2
    tar czf "$f.parcial" "$@" -C /datos . && tar tzf "$f.parcial" >/dev/null && chown "$de" "$f.parcial" && mv "$f.parcial" "$f" || { rm -f "$f.parcial"; exit 1; }
  ' copia "$fichero" "$(id -u):$(id -g)" "$@"; then
    echo "ERROR: no se han podido copiar los datos de $volumen, así que no se despliega. ¿Queda disco? df -h /"
    return 1
  fi
  COPIAS="$COPIAS $carpeta/$fichero"
  echo "ok: copia de $volumen, $(du -h "$carpeta/$fichero" | cut -f1)"
  ls -1 "$carpeta/$volumen".*.tgz | sort -r | tail -n "+$((cuantas + 1))" | while IFS= read -r x; do rm -f "$x"; done
}
esperar_sano() {
  for _ in $(seq "$2"); do
    [ "$(docker inspect -f '{{.State.Health.Status}}' "$1" 2>/dev/null)" = healthy ] && return 0
    [ "$(docker inspect -f '{{.RestartCount}}' "$1" 2>/dev/null || echo 9)" -lt 3 ] || return 1
    sleep 1
  done
  return 1
}
# Desde fuera y con el certificado de verdad: $1 dominio, $2 ruta.
certificado() {
  command -v curl >/dev/null || return 0
  for _ in $(seq 20); do
    curl -fs -m 5 -o /dev/null --resolve "$1:443:127.0.0.1" "https://$1$2" && { echo "ok: https://$1"; return 0; }
    sleep 3
  done
  echo "AVISO: https://$1 aún no responde con un certificado válido. Espera unos minutos; si sigue así, mira docker logs traefik."
}
'''


def etiquetas(s, p, commit):
    n = s["contenedor"]
    e = {"farlier.proyecto": p["nombre"], "farlier.entorno": p["entorno"], "farlier.commit": commit, "org.opencontainers.image.version": s["version"]}
    if not s["dominio"]:
        return e

    def ruta(nombre, dominios):
        r = f"traefik.http.routers.{nombre}"
        e.update({f"{r}.rule": " || ".join(f"Host(`{d}`)" for d in dominios), f"{r}.service": n, f"{r}.entrypoints": "websecure", f"{r}.tls.certresolver": "letsencrypt"})
    e.update({"traefik.enable": "true", "traefik.docker.network": "traefik_proxy", f"traefik.http.services.{n}.loadbalancer.server.port": str(s["puerto"])})
    ruta(n, s["dominio"])
    if s["redirige_desde"]:
        ruta(f"{n}-antiguo", s["redirige_desde"])
        m = f"traefik.http.middlewares.{n}-antiguo.redirectregex"
        e.update({f"traefik.http.routers.{n}-antiguo.middlewares": f"{n}-antiguo", f"{m}.permanent": "true", f"{m}.regex": "^https?://[^/]+/(.*)", f"{m}.replacement": f"https://{s['dominio'][0]}/${{1}}"})
    return e


def guion(p, elegidos, secretos, commit, registrar=True, repo=""):
    """El script completo. Va por la entrada de ssh, así que ningún secreto aparece en una línea de órdenes."""
    q = shlex.quote
    L = ["set -u", "umask 077", "NUEVOS=''; APARTADOS=''; EN_MARCHA=''; COPIAS=''", COMUNES,
         "T=$(mktemp -d)", "trap 'rm -rf \"$T\"' EXIT", "trap 'deshacer; exit 1' HUP INT TERM",
         # Dos proyectos a la vez se esperan, para no pisarse.
         "if command -v flock >/dev/null; then exec 9>\"/tmp/farlier-$(id -u).lock\"; flock -w 900 9 || { echo 'ERROR: hay otro despliegue en marcha'; exit 1; }; fi"]
    if elegidos:
        L.append(f"printf %s {q(secretos['REGISTRY_PASSWORD'])} | docker login {REGISTRO} -u {q(secretos['REGISTRY_USER'])} --password-stdin >/dev/null 2>&1 || {{ echo 'ERROR: el registro no acepta REGISTRY_USER y REGISTRY_PASSWORD'; exit 1; }}")
        L += [f"docker pull -q {q(s['ref'])} >/dev/null || {{ echo 'ERROR: no se puede bajar la imagen'; exit 1; }}" for s in elegidos]
    # Los volúmenes con nombre en los que se escribe: los que tienen datos.
    datos = {s["nombre"]: [v.split(":")[:2] for v in s["volumenes"] if not v.startswith("/") and not v.endswith(":ro")] for s in elegidos if s["arranca"]}
    for s in elegidos:
        if s["arranca"]:
            usa = " ".join(q(f"{destino}={v}") for v, destino in datos[s["nombre"]])
            L += [f"mismos_datos {q(x)} {'si' if s['datos_nuevos'] else 'no'} {usa} || exit 1" for x in [s["contenedor"], *s["sustituye"]]]
    if any(datos.get(s["nombre"]) and s["copias"] for s in elegidos):
        L.append("docker image inspect alpine:3 >/dev/null 2>&1 || docker pull -q alpine:3 >/dev/null || { echo 'ERROR: no se puede bajar alpine:3, que hace las copias'; exit 1; }")
    for s in elegidos:
        if not s["arranca"]:
            continue
        n, c = s["contenedor"], q(s["contenedor"])
        L += [f"# --- {n}", f"apartar {c} || {{ deshacer; exit 1; }}"] + [f"apartar {q(x)} || {{ deshacer; exit 1; }}" for x in s["sustituye"]]
        if s["copias"]:
            sin = " ".join(q(f"--exclude=./{x}") for x in s["copia_sin"])
            L += [f"copiar_datos {q(v)} {s['copias']} {sin} || {{ deshacer; exit 1; }}" for v, _ in datos[s["nombre"]]]
        if s["red"]:
            L.append(f"docker network inspect {q(s['red'])} >/dev/null 2>&1 || docker network create --internal {q(s['red'])} >/dev/null")
        entorno = [f"{k}={valor_env(v)}" for k, v in s["variables"].items()] + [f"{k}={secretos[k]}" for k in s["secretos"]]
        marcas = [f"{k}={v}" for k, v in etiquetas(s, p, commit).items()]
        L.append("printf '%s\\n' " + (" ".join(map(q, entorno)) or "''") + ' > "$T/env"')
        L.append("printf '%s\\n' " + " ".join(map(q, marcas)) + ' > "$T/etiquetas"')
        url = f"http://127.0.0.1:{s['puerto']}{s['salud']}"
        py = f"import urllib.request as u; u.urlopen({url!r}, timeout=4)"
        node = f"fetch({url!r}).then(r => process.exit(r.ok ? 0 : 1), () => process.exit(1))"
        probar = (f"if command -v wget >/dev/null; then wget -qO /dev/null {url}; elif command -v curl >/dev/null; then curl -fsS -o /dev/null {url}; "
                  f"elif command -v python3 >/dev/null; then python3 -c {q(py)}; else node -e {q(node)}; fi || exit 1")
        L += ["set --", f"se_comprueba_sola {q(s['ref'])} || set -- --health-cmd {q(probar)} --health-interval 10s --health-timeout 5s --health-start-period 30s"]
        orden = ["docker", "run", "-d", "--name", n, "--network", "traefik_proxy" if s["dominio"] else s["red"], "--restart", "unless-stopped", "--init",
                 "--security-opt", "no-new-privileges", "--memory", s["memoria"], "--pids-limit", "512", "--log-opt", "max-size=10m", "--log-opt", "max-file=3"]
        if s["fichero_env"]:
            orden += ["--env-file", s["fichero_env"]]
        for v in s["volumenes"]:
            orden += ["-v", v]
        orden += s["opciones"]
        L.append(f"NUEVOS=\"$NUEVOS {n}\"")
        conectar = f" && docker network connect {q(s['red'])} {c}" if s["red"] and s["dominio"] else ""
        L.append(f"{{ {' '.join(map(q, orden))} --env-file \"$T/env\" --label-file \"$T/etiquetas\" \"$@\" {q(s['ref'])} >/dev/null{conectar} && esperar_sano {c} {s['espera']}; }} || fallo {c}")
        L.append("echo " + q(f"ok: {n} {s['version']} responde"))
    L += ["# Todo responde: ya no hace falta lo anterior.", "for c in $APARTADOS; do docker rm -f \"$c-anterior\" >/dev/null 2>&1; done", "NUEVOS=''; APARTADOS=''"]
    if registrar:
        ficha = json.dumps({"proyecto": p["nombre"], "entorno": p["entorno"], "fichas": fichas(p, repo)}, ensure_ascii=False)
        L += [f"printf %s {q(ficha)} > \"$T/ficha\"", "hecho=",
              "for par in latest: dev:-dev; do",
              f"  imagen={CATALOGO}:${{par%%:*}}",
              "  docker image inspect \"$imagen\" >/dev/null 2>&1 || continue",
              "  docker run --rm -i --network none -v farlier-catalogo:/catalogo -v \"farlier-publico${par#*:}:/publico\" \"$imagen\" < \"$T/ficha\" && hecho=si",
              "done", "[ -n \"$hecho\" ] && echo 'ok: catálogo al día' || echo 'AVISO: el catálogo de farlier no se ha actualizado. El despliegue sí está hecho.'"]
    actuales = " ".join(s["contenedor"] for s in p["servicios"])
    L += [f"for c in $(docker ps --filter label=farlier.proyecto={p['nombre']} --filter label=farlier.entorno={p['entorno']} --format '{{{{.Names}}}}'); do",
          f"  case {q(f' {actuales} ')} in *\" $c \"*) ;; *) echo \"AVISO: $c sigue en marcha pero ya no está en farlier.toml. Para quitarlo: docker rm -f $c\" ;; esac", "done"]
    L += [f"certificado {q(d)} {q(s['salud'])}" for s in elegidos if s["arranca"] for d in s["dominio"] + s["redirige_desde"]]
    # Todo dentro de una función: si la conexión se corta a medias, no se ejecuta un trozo.
    return "principal() {\n" + "\n".join(L) + "\n}\nprincipal; exit $?\n"


# ---------- GitHub Actions ----------

def correr(*args, **k):
    return subprocess.run([str(a) for a in args], check=True, text=True, **k)


def salida(clave, valor):
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as f:
        f.write(f"{clave}={valor}\n")


def leer_secretos():
    s = {k: v for k, v in json.loads(os.environ.pop("SECRETOS", "") or "{}").items() if v}
    for v in s.values():
        for linea in v.splitlines():
            if len(linea.strip()) > 3 and linea.strip() not in ("true", "false"):
                print(f"::add-mask::{linea.strip()}")
    sys.stdout.flush()
    return s


class Vps:
    def __init__(self, secretos):
        self.t = tempfile.TemporaryDirectory()
        clave = pathlib.Path(self.t.name) / "clave"
        clave.touch(0o600)
        clave.write_text(secretos["VPS_SSH_KEY"].replace("\r", "").strip() + "\n")
        # Una conexión compartida: se abre con reintentos y luego se usa, así el script nunca se lanza dos veces.
        self.orden = ["ssh", "-i", clave, "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes", "-o", "StrictHostKeyChecking=accept-new", "-o", "ConnectTimeout=20",
                      "-o", "LogLevel=ERROR", "-o", "ServerAliveInterval=20", "-o", "ControlMaster=auto", "-o", f"ControlPath={self.t.name}/s", "-o", "ControlPersist=30",
                      "-p", secretos.get("VPS_PORT", "22"), f"{secretos['VPS_USER']}@{secretos['VPS_HOST']}"]
        self.orden = [str(x) for x in self.orden]

    def conectar(self):
        for espera in (5, 15, 30, 60, 0):
            r = subprocess.run([*self.orden, "true"], stdin=subprocess.DEVNULL, text=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if r.returncode == 0:
                return
            motivo = (r.stderr.strip().splitlines() or ["sin detalles"])[-1]
            if "Permission denied" in motivo:
                raise Fallo(f"el VPS no acepta la clave: revisa VPS_USER y VPS_SSH_KEY ({motivo})")
            if espera:
                print(f"El VPS no contesta por SSH ({motivo}). Se reintenta en {espera} s", flush=True)
                time.sleep(espera)
        raise Fallo(f"el VPS no contesta por SSH después de varios intentos: {motivo}. No se ha cambiado nada")

    def __call__(self, script, capturar=False):
        self.conectar()
        r = subprocess.run([*self.orden, "bash -s"], input=script, text=True, stdout=subprocess.PIPE if capturar else None)
        if r.returncode == 255:
            raise Fallo("se ha cortado la conexión con el VPS a mitad. Mira cómo ha quedado con docker ps -a antes de repetir")
        if r.returncode:
            raise Fallo("el despliegue no ha terminado bien. El motivo está justo encima")
        return r.stdout


def cambiados(desde, hasta="HEAD"):
    """Los ficheros que cambian desde un commit, o None si no se puede saber."""
    if not re.fullmatch(r"[0-9a-f]{40}", desde or ""):
        return None
    if subprocess.run(["git", "merge-base", "--is-ancestor", desde, hasta], capture_output=True).returncode:
        return None
    return correr("git", "diff", "--name-only", desde, hasta, capture_output=True).stdout.splitlines()


def hay_que_desplegar(s, ficheros):
    if ficheros is None or not s["rutas"]:
        return ficheros is None or bool(ficheros)
    siempre = ["farlier.toml", ".github/workflows/farlier.yml"]
    return any(fnmatch.fnmatch(f, r) for f in ficheros for r in s["rutas"] + siempre)


def comprobar_dns(servicios):
    """Sin DNS no hay certificado, y Let's Encrypt limita los intentos fallidos: mejor parar antes."""
    def ip(d):
        try:
            return socket.gethostbyname(d)
        except OSError:
            return ""
    vps = ip(REGISTRO)
    for d in [d for s in servicios for d in s["dominio"] + s["redirige_desde"]]:
        visto = ip(d)
        if not visto or visto != vps:
            raise Fallo(f"{d} apunta a {visto or 'ningún sitio'} y debe apuntar a {vps}. Corrige el DNS, o el dominio en farlier.toml. No se ha cambiado nada")


def desplegar():
    rama = os.environ["GITHUB_REF_NAME"]
    if rama not in ("develop", "main"):
        raise Fallo(f"la rama {rama} no se despliega: solo develop (dev) y main (producción)")
    p = cargar(".", "prod" if rama == "main" else "dev")
    secretos = leer_secretos()
    faltan = [k for k in (*SECRETOS_BASE, *(k for s in p["servicios"] for k in s["secretos"])) if not secretos.get(k)]
    if faltan:
        raise Fallo("faltan secretos en GitHub (Settings > Secrets and variables > Actions): " + ", ".join(dict.fromkeys(faltan)))
    for s in p["servicios"]:
        for k in s["secretos"]:
            if "\n" in secretos[k].strip("\n"):
                raise Fallo(f"el secreto {k} tiene varias líneas y no cabe en una variable")
            secretos[k] = secretos[k].strip("\n")
    vps, commit, repo = Vps(secretos), os.environ["GITHUB_SHA"], os.environ["GITHUB_REPOSITORY"]

    # Se compara con lo que hay en el VPS, no con el push anterior: si aquel falló, esto lo recoge.
    preguntas = "\n".join(
        f"echo {shlex.quote(s['nombre'])} \"$(docker {'inspect' if s['arranca'] else 'image inspect'} -f '{{{{index .Config.Labels \"farlier.commit\"}}}}' "
        f"{shlex.quote(s['contenedor'] if s['arranca'] else s['ref'])} 2>/dev/null)\"" for s in p["servicios"])
    en_vps = dict((linea.split() + [""])[:2] for linea in vps(preguntas or "true", capturar=True).splitlines() if linea.strip())
    todo = os.environ.get("GITHUB_EVENT_NAME") == "workflow_dispatch"
    elegidos = [s for s in p["servicios"] if todo or hay_que_desplegar(s, cambiados(en_vps.get(s["nombre"])))]
    for s in p["servicios"]:
        print(f"{s['contenedor']}: {'se despliega ' + s['version'] if s in elegidos else 'sin cambios'}", flush=True)
    comprobar_dns([s for s in elegidos if s["arranca"]])

    if elegidos and p["probar"]:
        print("::group::Pruebas", flush=True)
        correr("bash", "-euc", p["probar"])
        print("::endgroup::", flush=True)
    if elegidos:
        correr("docker", "login", REGISTRO, "-u", secretos["REGISTRY_USER"], "--password-stdin", input=secretos["REGISTRY_PASSWORD"], stdout=subprocess.DEVNULL)
    for s in elegidos:
        print(f"::group::Imagen de {s['nombre']}", flush=True)
        args = {"APP_VERSION": s["version"], **s["argumentos"]}
        correr("docker", "buildx", "build", "--push", "-f", s["dockerfile"], "--label", f"farlier.commit={commit}",
               *[x for k, v in args.items() for x in ("--build-arg", f"{k}={v}")],
               "-t", s["ref"], "-t", f"{REGISTRO}/{s['imagen']}:{s['version']}", s["contexto"])
        print("::endgroup::", flush=True)

    pendientes = []
    for g in p["programas"]:
        if not g["publicar"]:
            print(f"{g['nombre']}: `publicar` está en false, no se publica")
        elif rama != "main":
            print(f"{g['nombre']}: se publica al subir main")
        elif subprocess.run(["gh", "release", "view", f"v{g['version']}", "--repo", repo], capture_output=True).returncode == 0:
            print(f"{g['nombre']}: la {g['version']} ya está publicada. Para sacar otra, sube la versión")
        else:
            if json.loads(correr("gh", "api", f"repos/{repo}", capture_output=True).stdout)["private"]:
                raise Fallo(f"{g['nombre']}: el repositorio es privado y nadie podría descargarlo. Hazlo público o pon `publicar = false`")
            pendientes += [{"programa": g["nombre"], "sistema": x, "maquina": SISTEMAS[x][0], "msys2": g["msys2"] if x.startswith("windows") else ""} for x in g["sistemas"]]
    if len({x["programa"] for x in pendientes}) > 1:
        raise Fallo("un repositorio publica un solo programa, porque comparten las versiones de GitHub")
    # Si hay un programa por publicar, el catálogo espera a que exista: si no, enseñaría una descarga rota.
    if elegidos or not pendientes:
        vps(guion(p, elegidos, secretos, commit, registrar=not pendientes, repo=repo))
    salida("programas", json.dumps(pendientes))


def el_programa(p):
    return next(g for g in p["programas"] if g["publicar"])


def preparar():
    g, sistema = el_programa(cargar()), os.environ["SISTEMA"]
    ruta = pathlib.Path(os.environ["RUNNER_TEMP"]) / "construir.sh"
    ruta.write_text(f"set -eu\nexport VERSION={g['version']}\n" + g["construir"][SISTEMAS[sistema][1]] + "\n", encoding="utf-8", newline="\n")


def recoger():
    g, sistema = el_programa(cargar()), os.environ["SISTEMA"]
    destino = pathlib.Path("farlier-paquetes")
    destino.mkdir(exist_ok=True)
    hechos = [f for f in glob.glob(g["paquetes"]) if os.path.isfile(f)]
    esperado = f"{g['nombre']}-{g['version']}-{sistema}"
    if not any(os.path.basename(f).startswith(esperado) for f in hechos):
        raise Fallo(f"la compilación no ha dejado ningún {esperado}* en {g['paquetes']}. Hay: {', '.join(hechos) or 'nada'}")
    for f in hechos:
        if os.path.basename(f).startswith(esperado):
            shutil.copy(f, destino)


def publicar():
    import hashlib
    p, repo = cargar(), os.environ["GITHUB_REPOSITORY"]
    g = el_programa(p)
    paquetes = sorted(x for x in pathlib.Path("farlier-paquetes").iterdir() if x.is_file())
    sumas = pathlib.Path("farlier-paquetes/SHA256SUMS")
    sumas.write_text("".join(f"{hashlib.sha256(x.read_bytes()).hexdigest()}  {x.name}\n" for x in paquetes), encoding="utf-8", newline="\n")
    # Si al repetir el trabajo la versión ya está, solo falta avisar al catálogo.
    if subprocess.run(["gh", "release", "view", f"v{g['version']}", "--repo", repo], capture_output=True).returncode:
        correr("gh", "release", "create", f"v{g['version']}", *paquetes, sumas, "--repo", repo, "--target", os.environ["GITHUB_SHA"], "--title", f"{g['nombre']} {g['version']}", "--generate-notes")
    secretos = leer_secretos()
    Vps(secretos)(guion(p, [], secretos, os.environ["GITHUB_SHA"], repo=repo))


# ---------- en tu equipo ----------

def comprobar():
    for entorno, rama in (("dev", "develop"), ("prod", "main")):
        p = cargar(".", entorno)
        print(f"{rama} ({entorno})")
        for s in p["servicios"]:
            donde = ", ".join(f"https://{d}" for d in s["dominio"]) or (f"solo por la red {s['red']}" if s["arranca"] else "solo la imagen")
            print(f"  {s['contenedor']} {s['version']}: {donde}")
            for d in s["redirige_desde"]:
                print(f"    redirige desde https://{d}")
        for g in p["programas"]:
            print(f"  {g['nombre']} {g['version']}: " + ("no se publica (publicar = false)" if not g["publicar"] else "se publica al subir main" if entorno == "dev" else ", ".join(g["sistemas"])))
    secretos = dict.fromkeys(SECRETOS_BASE + tuple(k for s in p["servicios"] for k in s["secretos"]))
    print("Secretos que necesita en GitHub: " + ", ".join(secretos))


MODELO = '''nombre  = "{n}"
titulo  = "{n}"
resumen = "Qué hace, en una frase."
grupo   = "Servicios web"   # Servicios web, APIs, MCPs o Farlier
publico = false             # true: sale en la portada de farlier

[servicios.{n}]
dominio = "{n}.{{base}}"    # develop va a dev.{n}.{{base}}
puerto  = 8080
'''


def adoptar(args):
    aqui = pathlib.Path.cwd()
    origen = subprocess.run(["git", "remote", "get-url", "origin"], capture_output=True, text=True).stdout.strip()
    repo = re.sub(r"\.git$", "", origen).replace("\\", "/").split("/")[-1].split(":")[-1] or aqui.name
    if not (aqui / ".git").exists():
        raise Fallo("esto no es la raíz de un repositorio de git")
    if aqui == AQUI.parent:
        raise Fallo("farlier-heart ya se despliega así")
    if not (aqui / "farlier.toml").exists():
        listo = AQUI / "proyectos" / f"{repo}.toml"
        nombre = re.sub(r"[^a-z0-9]+", "-", repo.lower()).strip("-")
        (aqui / "farlier.toml").write_text(listo.read_text(encoding="utf-8") if listo.exists() else MODELO.format(n=nombre), encoding="utf-8", newline="\n")
        print("creado farlier.toml" + ("" if listo.exists() else ": revísalo"))
    flujos = aqui / ".github/workflows"
    flujos.mkdir(parents=True, exist_ok=True)
    for viejo in sorted(flujos.glob("*.yml")):
        if re.fullmatch(r"(deploy|desplegar)(-.*)?\.yml", viejo.name) and re.search(r"registry\.farlier\.org|/desplegar\.yml", viejo.read_text(encoding="utf-8")):
            viejo.unlink()
            print(f"quitado .github/workflows/{viejo.name}")
    if "--publico" in args:
        # Un repositorio público no puede usar workflows de uno privado: se lleva una copia de la herramienta.
        copia = aqui / ".github/farlier"
        copia.mkdir(exist_ok=True)
        shutil.copy(__file__, copia / "farlier.py")
        (copia / "base.txt").write_text(base_plataforma() + "\n", encoding="utf-8", newline="\n")
        t = (AQUI.parent / ".github/workflows/desplegar.yml").read_text(encoding="utf-8")
        t = re.sub(r"# <llamada>.*?# </llamada>\n", "on:\n  push:\n    branches: [develop, main]\n  workflow_dispatch:\n\nconcurrency:\n  group: farlier-${{ github.ref_name }}\n", t, flags=re.S)
        t = re.sub(r" *# <privado>.*?# </privado>\n", "", t, flags=re.S).replace("secrets.SECRETOS", "toJSON(secrets)").replace("${{ steps.herramienta.outputs.ruta }}", '""')
        t = "# Generado por farlier.py adoptar --publico. Para actualizarlo, vuelve a ejecutarlo.\n" + t.split("\n", 1)[1]
    else:
        t = (AQUI / "farlier.yml").read_text(encoding="utf-8")
    (flujos / "farlier.yml").write_text(t, encoding="utf-8", newline="\n")
    print("escrito .github/workflows/farlier.yml\n")
    os.chdir(aqui)
    comprobar()
    print("\nRevisa los cambios con git status, haz commit y sube develop.")


def main(args):
    for f in (sys.stdout, sys.stderr):
        f.reconfigure(encoding="utf-8")
    ordenes = {"comprobar": comprobar, "desplegar": desplegar, "preparar": preparar, "recoger": recoger, "publicar": publicar}
    try:
        if args and args[0] == "adoptar":
            adoptar(args[1:])
        elif len(args) == 1 and args[0] in ordenes:
            ordenes[args[0]]()
        else:
            sys.exit(__doc__)
    except Fallo as e:
        sys.exit(f"::error::{e}" if os.environ.get("GITHUB_ACTIONS") else f"farlier: {e}")
    except subprocess.CalledProcessError as e:
        sys.exit(f"::error::ha fallado {pathlib.Path(e.cmd[0]).name} {e.cmd[1] if len(e.cmd) > 1 else ''}. El motivo está encima")


if __name__ == "__main__":
    main(sys.argv[1:])
