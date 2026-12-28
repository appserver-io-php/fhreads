--TEST--
A listening ssl:// stream stays encrypted in other threads, with its context
--EXTENSIONS--
openssl
--FILE--
<?php
class Acceptor extends Thread {
    public $server;
    public function __construct($server) { $this->server = $server; }
    public function run() {
        $server = $this->server;
        while (true) {
            $client = @stream_socket_accept($server, 30);
            if (!$client) {
                echo "refused\n";
                continue;
            }
            $line = trim(fgets($client));
            fwrite($client, "echo $line\n");
            fclose($client);
            if ($line === 'quit') {
                return;
            }
        }
    }
}
$pem = tempnam(sys_get_temp_dir(), 'fhreads');
$config = tempnam(sys_get_temp_dir(), 'fhreads');
file_put_contents($config, "[req]\ndistinguished_name = dn\n[dn]\n");
$options = ['config' => $config, 'private_key_bits' => 2048, 'digest_alg' => 'sha256'];
$key = openssl_pkey_new($options);
$csr = openssl_csr_new(['commonName' => 'fhreads.test'], $key, $options);
openssl_x509_export(openssl_csr_sign($csr, null, $key, 2, $options), $certificate);
openssl_pkey_export($key, $private, null, $options);
file_put_contents($pem, $certificate . $private);

$context = stream_context_create(['ssl' => ['local_cert' => $pem, 'crypto_method' => STREAM_CRYPTO_METHOD_TLSv1_2_SERVER]]);
$server = stream_socket_server('ssl://127.0.0.1:0', $errno, $error, STREAM_SERVER_BIND | STREAM_SERVER_LISTEN, $context);
$name = stream_socket_get_name($server, false);
$t = new Acceptor($server);
$t->start();

$context = stream_context_create(['ssl' => ['verify_peer' => false, 'verify_peer_name' => false, 'capture_peer_cert' => true]]);
$client = stream_socket_client("ssl://$name", $errno, $error, 30, STREAM_CLIENT_CONNECT, $context);
var_dump(stream_get_meta_data($client)['crypto']['protocol']);
var_dump(openssl_x509_parse(stream_context_get_params($client)['options']['ssl']['peer_certificate'])['subject']['CN']);
fwrite($client, "hello\n");
var_dump(stream_get_contents($client));

/* whoever does not speak TLS is refused */
$client = stream_socket_client("tcp://$name");
fwrite($client, "hello, this is no handshake\n");
stream_get_contents($client);

$client = stream_socket_client("ssl://$name", $errno, $error, 30, STREAM_CLIENT_CONNECT, $context);
fwrite($client, "quit\n");
var_dump(stream_get_contents($client));
$t->join();
unlink($pem);
unlink($config);
?>
--EXPECT--
string(7) "TLSv1.2"
string(12) "fhreads.test"
string(11) "echo hello
"
refused
string(10) "echo quit
"
