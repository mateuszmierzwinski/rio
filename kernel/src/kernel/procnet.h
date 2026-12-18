/* procnet — /proc/net: interface counters, ARP cache, TCP and UDP tables,
 * in Linux's formats. */
#ifndef MINIKERN_KERNEL_PROCNET_H
#define MINIKERN_KERNEL_PROCNET_H

/* Registers the /proc/net files; part of procfiles_install. */
void procnet_install(void);

#endif
