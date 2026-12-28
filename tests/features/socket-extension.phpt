--TEST--
Socket objects of ext/sockets
--SKIPIF--
<?php
if (!extension_loaded('sockets')) die('skip ext/sockets required');
?>
--FILE--
<?php
class T extends Thread {
    public $server;
    public function __construct($server) { $this->server = $server; }
    public function run() {
        $client = socket_accept($this->server);
        $text = socket_read($client, 100, PHP_NORMAL_READ);
        socket_write($client, strtoupper($text));
        socket_close($client);
    }
}
$server = socket_create(AF_INET, SOCK_STREAM, SOL_TCP);
socket_bind($server, '127.0.0.1', 0);
socket_listen($server);
socket_getsockname($server, $address, $port);
$t = new T($server);
$t->start();
$client = socket_create(AF_INET, SOCK_STREAM, SOL_TCP);
socket_connect($client, $address, $port);
socket_write($client, "hello\n");
var_dump(socket_read($client, 100, PHP_NORMAL_READ));
$t->join();
/* our socket is still open */
var_dump(socket_getsockname($server, $address2, $port2), $port === $port2);
?>
--EXPECT--
string(6) "HELLO
"
bool(true)
bool(true)
