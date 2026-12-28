/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   HTTPResponse.hpp                                   :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/07/10 12:20:07 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/11/17 10:48:40 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef HTTPRESPONSE_HPP
#define HTTPRESPONSE_HPP

#include <string>
#include <map>
#include "http/HTTPStatus.hpp"

class HTTPResponse
{
public:
	HTTPResponse();
	HTTPResponse(const HTTPResponse &other);
	HTTPResponse &operator=(const HTTPResponse &other);
	~HTTPResponse();

	int getStatusCode() const;
	const std::string &getStatusMessage() const;
	const std::multimap<std::string, std::string> &getHeaders() const;
	const std::string &getBody() const;
	void setStatusCode(HTTPStatus code);
	void setStatusMessage(const std::string &message);
	void setHeader(const std::string &key, const std::string &value);
	void addHeader(const std::string &key, const std::string &value);
	void setBody(const std::string &newBody);

	std::string serialize() const;
	std::string serializeWithoutBody() const;

private:
	HTTPStatus _statusCode;
	std::string _statusMessage;
	std::multimap<std::string, std::string> _headers; // multimap: admite cabeceras repetidas (Set-Cookie) con addHeader().
	std::string _body;

	std::string serializeStatusLine() const;
	std::string serializeHeaders() const;
};

#endif