const mqtt = require('mqtt');
const express = require('express');
const http = require('http');
const socketIo = require('socket.io');
const fs = require('fs');
const path = require('path');

// Configuración del servidor web y WebSocket
const app = express();
const server = http.createServer(app);
const io = socketIo(server);

// Servir archivos estáticos
app.use(express.static('public'));

// Variables para almacenar los datos del sensor
let sensorData = {
    temperatura: 0,
    humedad: 0,
    presion: 0,
    gas: 0,
    ldr: 0,
    timestamp: new Date().toISOString()
};

let dispositivosEstado = {
    luces: false,
    aireAcondicionado: false,
    sistemaActivo: false
};

let alertas = [];
let historialDatos = [];

// Configuración del broker MQTT (usando un broker público para pruebas)
// En producción podrías usar Mosquitto local
const MQTT_BROKER = 'mqtt://localhost:1883'; // Broker público para pruebas
const CLIENT_ID = 'servidor_domiotica_' + Math.random().toString(16).substr(2, 8);

// Crear cliente MQTT
const client = mqtt.connect(MQTT_BROKER, {
    clientId: CLIENT_ID,
    clean: true,
    connectTimeout: 4000,
    username: '', // Si tu broker requiere autenticación
    password: '', // Si tu broker requiere autenticación
    reconnectPeriod: 1000,
});

// Topics MQTT
const TOPICS = {
    // Datos de sensores (ESP32 publica aquí)
    TEMPERATURA: 'casa/sensores/temperatura',
    HUMEDAD: 'casa/sensores/humedad',
    PRESION: 'casa/sensores/presion',
    GAS: 'casa/sensores/gas',
    LDR: 'casa/sensores/ldr',
    IR_CODE: 'casa/sensores/ir_code',
    
    // Control de dispositivos (Servidor publica, ESP32 se suscribe)
    LUCES_CMD: 'casa/control/luces',
    AIRE_CMD: 'casa/control/aire',
    SISTEMA_CMD: 'casa/control/sistema',
    
    // Estado de dispositivos (ESP32 publica aquí)
    LUCES_STATE: 'casa/estado/luces',
    AIRE_STATE: 'casa/estado/aire',
    SISTEMA_STATE: 'casa/estado/sistema'
};

// Función para guardar historial en archivo JSON
function guardarHistorial() {
    const datosParaGuardar = {
        timestamp: new Date().toISOString(),
        sensorData: sensorData,
        dispositivosEstado: dispositivosEstado
    };
    
    historialDatos.push(datosParaGuardar);
    
    // Mantener solo los últimos 1000 registros
    if (historialDatos.length > 1000) {
        historialDatos = historialDatos.slice(-1000);
    }
    
    // Guardar en archivo
    fs.writeFileSync('historial_datos.json', JSON.stringify(historialDatos, null, 2));
}

// Función para analizar datos y generar alertas
function analizarDatos() {
    const ahora = new Date();
    
    // Alerta por temperatura alta
    if (sensorData.temperatura > 38) {
        alertas.push({
            tipo: 'temperatura_alta',
            mensaje: `Temperatura alta: ${sensorData.temperatura.toFixed(1)}°C`,
            timestamp: ahora.toISOString(),
            nivel: 'warning'
        });
    }
    
    // Alerta por humedad alta
    if (sensorData.humedad > 80) {
        alertas.push({
            tipo: 'humedad_alta',
            mensaje: `Humedad alta: ${sensorData.humedad.toFixed(1)}%`,
            timestamp: ahora.toISOString(),
            nivel: 'warning'
        });
    }
    
    // Alerta por calidad de aire (gas bajo = mala calidad)
    if (sensorData.gas < 50) {
        alertas.push({
            tipo: 'aire_malo',
            mensaje: `Calidad de aire pobre: ${sensorData.gas.toFixed(1)}kΩ`,
            timestamp: ahora.toISOString(),
            nivel: 'error'
        });
    }
    
    // Mantener solo las últimas 50 alertas
    if (alertas.length > 50) {
        alertas = alertas.slice(-50);
    }
}

// Eventos del cliente MQTT
client.on('connect', () => {
    console.log('✅ Conectado al broker MQTT');
    console.log(`📡 Cliente ID: ${CLIENT_ID}`);
    
    // Suscribirse a todos los topics de sensores
    Object.values(TOPICS).forEach(topic => {
        if (!topic.includes('/control/')) { // No suscribirse a topics de control
            client.subscribe(topic, (err) => {
                if (!err) {
                    console.log(`📥 Suscrito a: ${topic}`);
                } else {
                    console.error(`❌ Error suscribiéndose a ${topic}:`, err);
                }
            });
        }
    });
});

client.on('message', (topic, message) => {
    const valor = parseFloat(message.toString());
    const ahora = new Date();
    
    console.log(`📨 Mensaje recibido - Topic: ${topic}, Valor: ${message.toString()}`);
    
    // Procesar según el topic
    switch (topic) {
        case TOPICS.TEMPERATURA:
            sensorData.temperatura = valor;
            break;
            
        case TOPICS.HUMEDAD:
            sensorData.humedad = valor;
            break;
            
        case TOPICS.PRESION:
            sensorData.presion = valor;
            break;
            
        case TOPICS.GAS:
            sensorData.gas = valor;
            break;
            
        case TOPICS.LDR:
            sensorData.ldr = valor;
            break;
            
        case TOPICS.IR_CODE:
            console.log(`🎮 Código IR recibido: ${message.toString()}`);
            io.emit('ir_code', message.toString());
            break;
            
        case TOPICS.LUCES_STATE:
            dispositivosEstado.luces = message.toString() === '1';
            break;
            
        case TOPICS.AIRE_STATE:
            dispositivosEstado.aireAcondicionado = message.toString() === '1';
            break;
            
        case TOPICS.SISTEMA_STATE:
            dispositivosEstado.sistemaActivo = message.toString() === '1';
            break;
    }
    
    // Actualizar timestamp
    sensorData.timestamp = ahora.toISOString();
    
    // Analizar datos para generar alertas
    analizarDatos();
    
    // Guardar historial cada 10 lecturas
    if (Math.random() < 0.1) { // Math.random()!!!???
        guardarHistorial();
    }
    
    // Enviar datos actualizados a todos los clientes web conectados
    io.emit('sensor_update', {
        sensores: sensorData,
        dispositivos: dispositivosEstado,
        alertas: alertas.slice(-5) // Últimas 5 alertas
    });
});

client.on('error', (error) => {
    console.error('❌ Error MQTT:', error);
});

client.on('offline', () => {
    console.log('📴 Cliente MQTT desconectado');
});

client.on('reconnect', () => {
    console.log('🔄 Reconectando al broker MQTT...');
});

// Funciones para controlar dispositivos
function controlarLuces(estado) {
    const comando = estado ? '1' : '0';
    client.publish(TOPICS.LUCES_CMD, comando);
    console.log(`💡 Enviando comando luces: ${estado ? 'ON' : 'OFF'}`);
}

function controlarAire(estado) {
    const comando = estado ? '1' : '0';
    client.publish(TOPICS.AIRE_CMD, comando);
    console.log(`❄️ Enviando comando aire: ${estado ? 'ON' : 'OFF'}`);
}

function controlarSistema(estado) {
    const comando = estado ? '1' : '0';
    client.publish(TOPICS.SISTEMA_CMD, comando);
    console.log(`🏠 Enviando comando sistema: ${estado ? 'ACTIVO' : 'INACTIVO'}`);
}

// Rutas de la API REST
app.get('/api/datos', (req, res) => {
    res.json({
        sensores: sensorData,
        dispositivos: dispositivosEstado,
        alertas: alertas.slice(-10)
    });
});

app.get('/api/historial', (req, res) => {
    try {
        const historial = JSON.parse(fs.readFileSync('historial_datos.json', 'utf8'));
        res.json(historial.slice(-100)); // Últimos 100 registros
    } catch (error) {
        res.json([]);
    }
});

app.post('/api/control/luces/:estado', (req, res) => {
    const estado = req.params.estado === 'on';
    controlarLuces(estado);
    res.json({ success: true, dispositivo: 'luces', estado: estado });
});

app.post('/api/control/aire/:estado', (req, res) => {
    const estado = req.params.estado === 'on';
    controlarAire(estado);
    res.json({ success: true, dispositivo: 'aire', estado: estado });
});

app.post('/api/control/sistema/:estado', (req, res) => {
    const estado = req.params.estado === 'on';
    controlarSistema(estado);
    res.json({ success: true, dispositivo: 'sistema', estado: estado });
});

// WebSocket para tiempo real
io.on('connection', (socket) => {
    console.log('🌐 Cliente web conectado');
    
    // Enviar datos actuales al cliente recién conectado
    socket.emit('sensor_update', {
        sensores: sensorData,
        dispositivos: dispositivosEstado,
        alertas: alertas.slice(-5)
    });
    
    // Manejar comandos desde el cliente web
    socket.on('control_device', (data) => {
        const { dispositivo, estado } = data;
        
        switch (dispositivo) {
            case 'luces':
                controlarLuces(estado);
                break;
            case 'aire':
                controlarAire(estado);
                break;
            case 'sistema':
                controlarSistema(estado);
                break;
        }
    });
    
    socket.on('disconnect', () => {
        console.log('🌐 Cliente web desconectado');
    });
});

// Función para mostrar estadísticas en consola cada 30 segundos
setInterval(() => {
    console.log('\n📊 === ESTADO ACTUAL ===');
    console.log(`🌡️  Temperatura: ${sensorData.temperatura.toFixed(1)}°C`);
    console.log(`💧 Humedad: ${sensorData.humedad.toFixed(1)}%`);
    console.log(`📊 Presión: ${sensorData.presion.toFixed(1)}hPa`);
    console.log(`💨 Gas: ${sensorData.gas.toFixed(1)}kΩ`);
    console.log(`☀️  LDR: ${sensorData.ldr}`);
    console.log(`💡 Luces: ${dispositivosEstado.luces ? 'ON' : 'OFF'}`);
    console.log(`❄️  Aire: ${dispositivosEstado.aireAcondicionado ? 'ON' : 'OFF'}`);
    console.log(`🏠 Sistema: ${dispositivosEstado.sistemaActivo ? 'ACTIVO' : 'INACTIVO'}`);
    console.log(`⚠️  Alertas activas: ${alertas.length}`);
    console.log('========================\n');
}, 30000);

// Iniciar servidor
const PORT = process.env.PORT || 3000;
server.listen(PORT, () => {
    console.log(`🚀 Servidor MQTT casero iniciado en puerto ${PORT}`);
    console.log(`🌐 Interfaz web: http://localhost:${PORT}`);
    console.log(`📡 Broker MQTT: ${MQTT_BROKER}`);
});

// Manejo elegante de cierre
process.on('SIGINT', () => {
    console.log('\n🛑 Cerrando servidor...');
    guardarHistorial();
    client.end();
    server.close(() => {
        console.log('✅ Servidor cerrado correctamente');
        process.exit(0);
    });
});