/* ************************************************************************** */
/*                                                                            */
/*   CgiHandler.hpp                                                          */
/*                                                                            */
/*   Este modulo lo hice autocontenido a proposito: todavia no depende de   */
/*   Config ni de HTTPRequest, para poder terminarlo e integrarlo mas       */
/*   tarde sin pisar el trabajo de mis compis en esas otras partes.         */
/*                                                                            */
/* ************************************************************************** */

/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   CgiHandler.hpp                                     :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ismherna <ismherna@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/07/03 15:25:37 by ismherna          #+#    #+#             */
/*   Updated: 2026/07/28 00:00:00 by ismherna         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef CGI_HANDLER_HPP
#define CGI_HANDLER_HPP

#include <string>
#include <map>
#include <vector>
#include <ctime>
#include <sys/types.h>

class CgiHandler
{
public:
	enum State
	{
		NOT_STARTED,
		RUNNING,
		DONE, // salida completa; el proceso hijo puede seguir vivo
		TIMED_OUT,
		TERMINATING
	};

	enum StdinWriteResult
	{
		STDIN_WRITE_HANDLED,
		STDIN_WRITE_RETRY,
		STDIN_WRITE_FAILED
	};

	// Error al guardar la salida del CGI. Lo consulta el server tras
	// readFromStdout() para decidir la respuesta HTTP (este modulo no conoce HTTP).
	enum OutputError
	{
		OUTPUT_OK,
		OUTPUT_TOO_LARGE,	   // el body supera MAX_BODY_SIZE
		OUTPUT_STORAGE_FAILED // no se ha podido crear o escribir el fichero temporal
	};

	// Guardo aqui lo minimo que necesito para lanzar un CGI, desacoplado
	// de HTTPRequest/Config. Cuando conecte esto con el resto del server,
	// simplemente relleno esta struct a partir de esas clases reales.
	struct Request
	{
		std::string method;						  // GET, POST, DELETE...
		std::string scriptPath;					  // ruta absoluta o relativa al script en disco
		std::string scriptName;					  // ruta URL del script (SCRIPT_NAME); si viene vacia uso scriptPath
		std::string pathInfo;						  // parte de la URL despues del script
		std::string queryString;					  // lo que va tras el '?'
		std::string serverProtocol;				  // "HTTP/1.1"; si viene vacio asumo ese valor
		std::string remoteAddr;					  // ip del cliente
		std::string contentType;					  // Content-Type del body, si lo hay
		std::string body;							  // body completo, ya des-chunkeado si aplica
		std::map<std::string, std::string> headers; // resto de headers HTTP
	};

	CgiHandler();
	~CgiHandler();

	// Lanzo el proceso CGI. interpreterPath puede venir vacio si el script
	// es autoejecutable (shebang). Si falla el setup tras fork, devuelve false
	// con estado TERMINATING para que el caller conserve el handler y lo recoja.
	bool start(const Request &request, const std::string &interpreterPath);

	// fd de escritura hacia el stdin del CGI (lo uso para mandar el body en POST).
	// Devuelvo -1 si el CGI no ha arrancado o ya no queda body pendiente.
	int getStdinFd() const;

	// fd de lectura del stdout del CGI.
	// Devuelvo -1 si el CGI no ha arrancado o ya se cerro (EOF alcanzado).
	int getStdoutFd() const;

	// Escribo un trozo del body pendiente al pipe de stdin.
	// OJO: solo debo llamar a esto cuando poll() marque POLLOUT en getStdinFd().
	// Cierro el fd automaticamente en cuanto ya no queda body por mandar.
	StdinWriteResult writeToStdin();

	// Leo del pipe de stdout y acumulo en el buffer interno.
	// OJO: solo debo llamar a esto cuando poll() marque POLLIN en getStdoutFd().
	// Con EOF, o al recibir los bytes de Content-Length, cierro stdout y paso a DONE.
	void readFromStdout();

	// Devuelvo true cuando la salida esta completa y ya se puede responder.
	// No implica que el proceso haya terminado: eso lo gestiona checkTermination().
	bool isComplete() const;

	// Devuelvo true si se ha superado el timeout y solicito terminar el CGI
	// sin esperar bloqueantemente a que el proceso salga.
	bool checkTimeout();

	State getState() const;

	// Salida cruda del script que se guarda en memoria (headers CGI + body),
	// lista para separar con splitOutput() una vez isComplete() sea true.
	// Si el body se ha pasado a fichero, aqui solo quedan las cabeceras.
	const std::string &getRawOutput() const;

	// --- Salida del CGI (memoria o fichero temporal) ---
	//
	// Las cabeceras se guardan siempre en memoria. El body tambien, salvo que
	// supere MEMORY_BODY_LIMIT: entonces se pasa a un fichero temporal ya
	// borrado del disco (solo existe mientras haya fds abiertos), y el server
	// lo envia al cliente con el mismo mecanismo que los ficheros estaticos.

	OutputError getOutputError() const;

	// true si el CGI ha escrito algo (cabeceras o body).
	bool hasOutput() const;

	// Cabeceras CGI ya separadas y body en memoria. Si el body esta en
	// fichero, body queda vacio. Si el script no mando cabeceras, todo es body.
	void getOutput(std::map<std::string, std::string> &headers, std::string &body) const;

	// true si el body se ha guardado en un fichero temporal.
	bool hasBodyFile() const;

	// Tamano del body (en memoria o en fichero), ya recortado al Content-Length del CGI.
	size_t getBodySize() const;

	// Cedo el fd de lectura del fichero temporal (posicionado al principio del
	// body). Desde ese momento lo cierra quien lo recibe, no este handler.
	int releaseBodyFd();

	// Mato al hijo sin esperarlo y cierro sus pipes.
	void requestTermination();

	// Intento recoger al hijo sin bloquear; el server lo llama en cada vuelta del
	// loop. Devuelvo true cuando ya se puede borrar el handler.
	bool checkTermination();

	// Limpieza final bloqueante para el destructor; no usar en el loop del server.
	void terminate();

	// Cierro el pipe de stdin (si sigue abierto) para que el CGI vea EOF.
	// Lo ponemos publico para poder cerrarlo desde el server en caso de que
	// el CGI cierre el stdin sin terminar el proceso.
	void closeStdin();

	// Separo la salida cruda del CGI en headers + body, siguiendo el
	// formato CGI estandar (cabeceras, linea en blanco, body). Si el
	// script no imprime cabeceras, trato todo el output como body.
	static bool splitOutput(const std::string &raw, std::map<std::string, std::string> &headers,
							 std::string &body);

private:
	State _state;
	pid_t _pid;
	int _stdinFd;  // extremo de escritura, padre -> hijo (stdin del CGI)
	int _stdoutFd; // extremo de lectura, hijo -> padre (stdout del CGI)

	std::string _pendingBody;
	size_t _bodyBytesSent;
	std::string _rawOutput;

	size_t _headerSearchPos;	// desde donde seguir buscando el final de las cabeceras
	bool _headersParsed;		// ya se donde acaban las cabeceras (o que no hay)
	bool _headerless;			// el script no ha mandado cabeceras: todo es body
	size_t _headerEnd;			// fin del bloque de cabeceras en _rawOutput
	size_t _bodyStart;			// inicio del body en _rawOutput (tras el separador)
	bool _hasContentLength;		// el CGI ha mandado un Content-Length valido
	size_t _expectedBodySize;	// valor de ese Content-Length

	size_t _bodySize;			// bytes de body guardados (memoria o fichero)
	int _bodyWriteFd;			// fichero temporal: extremo con el que escribo
	int _bodyReadFd;			// fichero temporal: extremo que leera el server
	bool _bodyInFile;			// el body se ha pasado a fichero temporal
	OutputError _outputError;

	time_t _startTime;
	static const int TIMEOUT_SECONDS = 10;

	// Limites de la salida del CGI (ver getOutput()).
	static const size_t MAX_HEADER_SIZE = 16 * 1024;			// sin separador antes de esto: no hay cabeceras
	static const size_t MEMORY_BODY_LIMIT = 1024 * 1024;		// a partir de aqui el body va a fichero
	static const size_t MAX_BODY_SIZE = 1024 * 1024 * 1024;	// tope total del body (1 GiB)

	// --- Helpers de start(), separados para que cada uno se entienda solo ---

	// Codigo que se ejecuta unicamente dentro del proceso hijo: redirige
	// stdin/stdout a los pipes, se cambia al directorio del script y hace
	// execve. Si algo falla, termina el proceso con _exit(1); nunca vuelve.
	void runChild(const Request &request, const std::string &interpreterPath, int inPipe[2],
				  int outPipe[2]) const;

	// Codigo que se ejecuta unicamente en el proceso padre justo despues
	// del fork: cierra los extremos de los pipes que no le corresponden,
	// pone los suyos en no bloqueante y deja el objeto listo para el poll().
	bool setupParent(pid_t childPid, int inPipe[2], int outPipe[2], const Request &request);

	void closeStdout();
	bool reapChild(bool blocking = false);

	// Guardado de la salida (llamadas desde readFromStdout()).
	bool storeOutput(const char *data, size_t len);
	bool locateHeaders();
	bool spillBodyToFile();
	bool writeBodyToFile(const char *data, size_t len);
	bool openBodyFile();
	void closeBodyFiles();
	void completeOutput();
	bool failOutput(OutputError error);
	static bool writeAll(int fd, const char *data, size_t len);
	static bool findHeaderEnd(const std::string &raw, size_t from, size_t &headerEnd,
							  size_t &separatorLen);
	static void parseHeaders(const std::string &headerBlock,
							 std::map<std::string, std::string> &headers);

	std::vector<std::string> buildEnv(const Request &request) const;
	char **envToArgv(const std::vector<std::string> &env) const;

	// No lo hago copiable: gestiona recursos del sistema (fds, pid del hijo),
	// y copiarlo llevaria a un doble cierre o a un doble kill.
	CgiHandler(const CgiHandler &other);
	CgiHandler &operator=(const CgiHandler &other);
};

#endif
