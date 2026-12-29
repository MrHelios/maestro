#pragma once

#include <string>

// ---------------------------------------------------------------------------
// FileProbe: sondeos de solo lectura del filesystem que usa app/ para los
// avisos de contexto del MessageBar (el mensaje permanente del Editor):
// permisos del usuario actual, si el proceso corre como root y si un archivo
// parece binario. Son funciones puras: no modifican nada ni cachean estado.
// ---------------------------------------------------------------------------
namespace filesystem {

// true si el proceso corre con effective uid 0 (root).
bool isRootUser();

// true si el usuario actual puede LEER `path` (access(2) con R_OK).
// false si el archivo no existe o no hay permiso.
bool fileReadable(const std::string& path);

// true si el usuario actual puede ESCRIBIR `path` (access(2) con W_OK).
// Ojo: root siempre pasa (el kernel le concede la escritura), igual que
// access(2): el aviso de "sin permiso de escritura" jamas aparece corriendo
// como root.
//
// ACOPLAMIENTO CON EL GUARDADO: este sondeo modela el guardado IN-PLACE de
// Document::saveToFile (ofstream binary|trunc sobre la misma ruta): abrir
// para truncate exige W_OK sobre el ARCHIVO y no exige permiso alguno sobre
// el directorio (la entrada ya existe). Por eso el aviso "no tiene permisos
// para modificar este archivo" es hoy exactamente la capacidad de guardar:
// 444 => aviso y guardado fallido; 644 dentro de un directorio solo-lectura
// => sin aviso y guardado exitoso.
// Si el guardado pasara a temporal + rename atomico (ver la "Nota futura"
// en Document.cpp), el permiso decisivo pasaria a ser el de ESCRITURA DEL
// DIRECTORIO PADRE (crear el temp y renombrar sobre el objetivo) y este
// sondeo + el aviso deberian revisarse: un 444 en directorio escribible
// podria reemplazarse y un 644 en directorio de solo lectura no guardaria.
bool fileWritable(const std::string& path);

// true si los primeros bytes del archivo contienen un NUL (heuristica de
// "binario" misma que usa la inspeccion Git para desactivar las marcas).
// Un archivo que no se puede abrir no es binario (false).
bool fileLooksBinary(const std::string& path);

} // namespace filesystem