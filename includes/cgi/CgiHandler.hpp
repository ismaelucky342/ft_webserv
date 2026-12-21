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
		DONE,
		FAILED,
		TIMED_OUT,
		TERMINATING
	};

	enum StdinWriteResult
	{
		STDIN_WRITE_HANDLED,
		STDIN_WRITE_RETRY,
		STDIN_WRITE_FAILED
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
	// Al detectar EOF cierro stdout; checkProcess confirma aparte que el hijo salio.
	void readFromStdout();

	// Devuelvo true cuando el CGI ha terminado de escribir (EOF) y ya
	// he recogido el proceso con waitpid.
	bool isComplete() const;

	// Devuelvo true si se ha superado el timeout y solicito terminar el CGI
	// sin esperar bloqueantemente a que el proceso salga.
	bool checkTimeout();

	State getState() const;

	// Salida cruda del script (headers CGI + body), lista para separar
	// con splitOutput() una vez isComplete() sea true.
	const std::string &getRawOutput() const;

	// Solicito terminar el hijo y cierro sus pipes; el server lo recoge despues
	// llamando a checkTermination() desde el loop principal.
	void requestTermination();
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

	// Comprueba sin bloquear si el CGI terminó; separa fallo de proceso vivo.
	bool checkProcess();

private:
	State _state;
	pid_t _pid;
	int _stdinFd;  // extremo de escritura, padre -> hijo (stdin del CGI)
	int _stdoutFd; // extremo de lectura, hijo -> padre (stdout del CGI)

	std::string _pendingBody;
	size_t _bodyBytesSent;
	std::string _rawOutput;

	time_t _startTime;
	int _lastWaitError; // errno de la ultima llamada a waitpid() que devolvio error (0 si no hubo error)
	bool _terminationSignalSent;
	int _lastKillError;
	static const int TIMEOUT_SECONDS = 10;

	enum ChildReapResult // describe el resultado de una llamada concreta a waitpid()
	{
		CHILD_RUNNING,		// el hijo sigue vivo
		CHILD_REAPED,		// el hijo terminó y fue recogido con waitpid()
		CHILD_NOT_WAITABLE, // no queda un hijo esperable con ese PID (ECHILD)
		CHILD_WAIT_ERROR	// waitpid() devolvió error (errno != ECHILD)
	};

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
	ChildReapResult reapChild(bool blocking = false);
	bool sendTerminationSignal();

	std::vector<std::string> buildEnv(const Request &request) const;
	char **envToArgv(const std::vector<std::string> &env) const;

	// No lo hago copiable: gestiona recursos del sistema (fds, pid del hijo),
	// y copiarlo llevaria a un doble cierre o a un doble kill.
	CgiHandler(const CgiHandler &other);
	CgiHandler &operator=(const CgiHandler &other);
};

#endif
