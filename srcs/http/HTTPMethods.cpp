#include "http/HTTPMethods.hpp"

/**
 * Converts a string to an HTTPMethod.
 *
 * method: The string to convert.
 * Returns: The corresponding HTTPMethod.
 */
HTTPMethod stringToHTTPMethod(const std::string &method)
{
	if (method == "GET")
		return GET;
	if (method == "HEAD")
		return HEAD;
	if (method == "POST")
		return POST;
	if (method == "DELETE")
		return DELETE;
	throw std::runtime_error("Invalid HTTP method: " + method);
}

/**
 * Converts an HTTPMethod to its string representation.
 *
 * method: The HTTP method to convert.
 * Returns: The corresponding string.
 */
std::string HTTPMethodToString(HTTPMethod method)
{
	switch (method)
	{
		case GET:
			return "GET";
		case HEAD:
			return "HEAD";
		case POST:
			return "POST";
		case DELETE:
			return "DELETE";
		default:
			throw std::runtime_error("Invalid HTTP method");
	}
}