/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   constants.hpp                                      :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:40:01 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 18:32:57 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef CONSTANTS_HPP
#define CONSTANTS_HPP

const int CLIENT_TIMEOUT = 30;
const int POLL_TIMEOUT = 1000; // 1 segundo para revisar timeouts de clientes y poder salir del bucle si g_running se pone a 0 (SIGINT).
const int SESSION_IDLE_SECONDS = 30 * 60;
const int SESSION_CAPACITY = 4096; // Máximo por servidor virtual y puerto.

#define FILE_BUFFER_SIZE 8192

#endif
