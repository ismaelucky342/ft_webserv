/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   Config.cpp                                         :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/07/03 15:28:35 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/11/06 00:27:47 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "config/Config.hpp"
#include "debug.hpp"
/**
 * Default constructor for the Config class. Initializes default values for
 * root and index, and starts without listening endpoints.
 *
 * root: Default root directory ("html/").
 * index: Default index file ("index.html").
 * server_name: Default server name ("").
 * _listens: Default listening endpoint ("0.0.0.0:80").
 * _client_max_body_size: Default maximum client body size (1 MB).
 */
Config::Config() : _root("html/"), _index("index.html"),
	_hasAutoindex(false), _autoindex(false), _hasRedirect(false),
	_redirectCode(OK), _server_name(""),
	_listens(), _clientMaxBodySize(1024L * 1024L), _locations()
{
	DEBUG_OUT << BOLD_GREEN << "Config default constructor called" << RESET << std::endl;
}

/**
 * Copy constructor for the Config class. Creates a new Config object as a copy
 * of another.
 */
Config::Config(const Config &other)
	: _root(other._root), _index(other._index),
	  _hasAutoindex(other._hasAutoindex), _autoindex(other._autoindex),
	  _hasRedirect(other._hasRedirect), _redirectCode(other._redirectCode),
	  _redirectTarget(other._redirectTarget),
	  _server_name(other._server_name), _listens(other._listens),
	  _errorPages(other._errorPages),
	  _clientMaxBodySize(other._clientMaxBodySize), _locations(other._locations)
{
	DEBUG_OUT << BOLD_GREEN << "Config copy constructor called" << RESET << std::endl;
}

/**
 * Assignment operator for the Config class. Assigns values from another Config
 * object to this one.
 */
Config &Config::operator=(const Config &other)
{
	if (this != &other)
	{
		_root = other._root;
		_index = other._index;
		_hasAutoindex = other._hasAutoindex;
		_autoindex = other._autoindex;
		_hasRedirect = other._hasRedirect;
		_redirectCode = other._redirectCode;
		_redirectTarget = other._redirectTarget;
		_server_name = other._server_name;
		_listens = other._listens;
		_errorPages = other._errorPages;
		_clientMaxBodySize = other._clientMaxBodySize;
		_locations = other._locations;
	}
	DEBUG_OUT << BOLD_GREEN << "Config assignment operator called" << RESET << std::endl;
	return *this;
}

/**
 * Destructor for the Config class. Cleans up resources if necessary.
 */
Config::~Config()
{
	DEBUG_OUT << BOLD_RED << "Config destructor called" << RESET << std::endl;
}

/**
 * Gets the root directory.
 * @return The root directory.
 */
std::string Config::getRoot() const
{
	return _root;
}

/**
 * Gets the index file.
 * @return The index file.
 */
std::string Config::getIndex() const
{
	return _index;
}

bool Config::hasAutoindex() const
{
	return _hasAutoindex;
}

bool Config::getAutoindex() const
{
	return _autoindex;
}

bool Config::hasRedirect() const
{
	return _hasRedirect;
}

HTTPStatus Config::getRedirectCode() const
{
	return _redirectCode;
}

const std::string &Config::getRedirectTarget() const
{
	return _redirectTarget;
}

/*
 * Gets the error page path for a specific error code.
 * @param errorCode The HTTP error code.
 * @return The path to the corresponding error page, or an empty string if not set.
 */
std::string Config::getErrorPage(int errorCode) const
{
	std::map<int, std::string>::const_iterator it = _errorPages.find(errorCode);
	if (it != _errorPages.end())
		return it->second;
	return "";
}

/**
 * Gets the maximum accepted request body size in bytes.
 */
size_t Config::getClientMaxBodySize() const
{
	return _clientMaxBodySize;
}

/**
 * Sets the root directory.
 * @param root The root directory.
 */
void Config::setRoot(const std::string &root)
{
	_root = root;
}

/**
 * Sets the index file.
 * @param index The index file.
 */
void Config::setIndex(const std::string &index)
{
	_index = index;
}

void Config::setAutoindex(bool enabled)
{
	_autoindex = enabled;
	_hasAutoindex = true;
}

void Config::setRedirect(HTTPStatus code, const std::string &target)
{
	_redirectCode = code;
	_redirectTarget = target;
	_hasRedirect = true;
}

/**
 * Gets every listening endpoint configured for this server.
 */
const std::vector<Listen> &Config::getListens() const
{
	return _listens;
}

/**
 * Gets the locations configured for this server, in declaration order.
 */
const std::vector<Location> &Config::getLocations() const
{
	return _locations;
}

/**
 * Gets the server name.
 * @return The server name, or an empty string if it was not configured.
 */
std::string Config::getServerName() const
{
	return _server_name;
}

/**
 * Adds a listening endpoint to this server.
 */
void Config::addListen(const Listen &listen)
{
	_listens.push_back(listen);
}

/**
 * Adds a location to this server.
 */
void Config::addLocation(const Location &location)
{
	_locations.push_back(location);
}

/**
 * Sets the server name.
 * @param serverName The server name.
 */
void Config::setServerName(const std::string &serverName)
{
	_server_name = serverName;
}

/**
 * Sets the error page path for a specific error code.
 * @param errorCode The HTTP error code.
 * @param errorPagePath The path to the corresponding error page.
 */
void Config::setErrorPage(int errorCode, const std::string &errorPagePath)
{
	_errorPages.insert(std::make_pair(errorCode, errorPagePath));
}

/**
 * Sets the maximum accepted request body size in bytes.
 */
void Config::setClientMaxBodySize(size_t clientMaxBodySize)
{
	_clientMaxBodySize = clientMaxBodySize;
}

/**
 * Prints the configuration values.
 */
void Config::print() const
{
	DEBUG_OUT << BOLD_GREEN << "Config values:" << RESET << std::endl;
	DEBUG_OUT << "  Root: " << _root << std::endl;
	DEBUG_OUT << "  Index: " << _index << std::endl;
	if (_hasAutoindex)
		DEBUG_OUT << "  Autoindex: " << (_autoindex ? "ON" : "OFF")
			<< " (hasAutoindex=true)" << std::endl;
	else
		DEBUG_OUT << "  Autoindex: <not set> (hasAutoindex=false)" << std::endl;
	if (_hasRedirect)
		DEBUG_OUT << "  Return: " << _redirectCode << " " << _redirectTarget
			<< " (hasRedirect=true)" << std::endl;
	else
		DEBUG_OUT << "  Return: <not set> (hasRedirect=false)" << std::endl;
	DEBUG_OUT << "  Listens:" << std::endl;
	for (size_t i = 0; i < _listens.size(); ++i)
		DEBUG_OUT << "    [" << i << "] "
			<< _listens[i].getInterface() << ":"
			<< _listens[i].getPort() << std::endl;
	DEBUG_OUT << "  Server name: " << _server_name << std::endl;
	DEBUG_OUT << "  Client max body size: "
		<< _clientMaxBodySize << " bytes" << std::endl;
	DEBUG_OUT << "  Error Pages:" << std::endl;
	for (std::map<int, std::string>::const_iterator it = _errorPages.begin();
		 it != _errorPages.end(); ++it)
		DEBUG_OUT << "    " << it->first << ": " << it->second << std::endl;
	DEBUG_OUT << "  Locations:" << std::endl;
	for (size_t i = 0; i < _locations.size(); ++i)
		_locations[i].print();
}


/**
 * Finds the most specific Location that matches the given path.
 * @param path The request path to match against the configured Locations.
 * @return A pointer to the matching Location, or NULL if none is found.
 */
const Location* Config::findLocation(const std::string &path) const
{
	const Location* location = NULL;
	
	for (size_t i = 0; i < _locations.size(); ++i) // Por cada location del config...
	{
		std::string locationPath = _locations[i].getPath();
		size_t locationPathLength = locationPath.length();

		if (locationPath == "/" || (path.compare(0, locationPathLength, locationPath) == 0 && (path.length() == locationPathLength || path[locationPathLength] == '/'))) //Si la location es "/" o Si el path de la petición empieza por la location y es una ruta completa o termina en '/'. Con esto evitamos que coja como location una parcial, ej location /images para la petición /images2  X no valida X
			if (location == NULL || locationPathLength > location->getPath().length()) // Si no hay location seleccionada o la nueva es más específica (más larga), la seleccionamos.
				location = &_locations[i];
	}
	return location;
}
