#define ENABLE_USER_AUTH
#define ENABLE_DATABASE

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <FirebaseClient.h>

// WiFi credentials
const char* WIFI_SSID     = "UW MPSK";
const char* WIFI_PASSWORD = ""; // hide for safety

// Firebase credentials
const char* WEB_API_KEY   = ""; // hide for safety
const char* USER_EMAIL    = ""; // hide for safety
const char* USER_PASSWORD = ""; // hide for safety
const char* DB_URL        = ""; // hide for safety

// Ultrasonic sensor pins
const int trigPin = 5;
const int echoPin = 4;
const float soundSpeed = 0.034;   // cm per microsecond

// Duty cycle configuration
const unsigned long ACTIVE_TIME_MS = 3000;  // 3 seconds active
const unsigned long SLEEP_TIME_S   = 32;    // 12 seconds deep sleep

// Presence detection threshold
const float PRESENCE_THRESHOLD_CM = 80.0;   // object considered "present" if distance < 80 cm

// Firebase objects
UserAuth user_auth(WEB_API_KEY, USER_EMAIL, USER_PASSWORD);
FirebaseApp app;

WiFiClientSecure ssl_client1, ssl_client2;
using AsyncClient = AsyncClientClass;
AsyncClient async_client1(ssl_client1), async_client2(ssl_client2);

RealtimeDatabase Database;
AsyncResult dbResult;

// Function declarations
float measureDistance();
void connectToWiFi();
void initFirebase();
void sendPresenceToFirebase(float avgDistance, bool objectPresent);
void processData(AsyncResult &aResult);

void setup() {
  Serial.begin(115200);
  delay(2000);

  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);

  Serial.println();
  Serial.println("Wake up - starting active window");

  // 1 - Connect to WiFi
  connectToWiFi();

  // 2 - Initialize Firebase
  initFirebase();

  // Wait for Firebase app to be ready, up to 10 seconds
  Serial.println("Waiting for Firebase app to be ready...");
  unsigned long t0 = millis();
  while (!app.ready() && millis() - t0 < 10000) {
    app.loop();
    delay(10);
  }

  if (!app.ready()) {
    Serial.println("Firebase app not ready. Will skip upload for this cycle.");
  } else {
    Serial.println("Firebase app is ready.");
  }

  // 3 - Active window: read distance for 3 seconds
  Serial.println("Measuring distance during active window...");
  unsigned long startTime = millis();
  float sumDist = 0.0;
  int sampleCount = 0;

  while (millis() - startTime < ACTIVE_TIME_MS) {
    app.loop();  // keep Firebase tasks alive

    float d = measureDistance();
    sumDist += d;
    sampleCount++;

    delay(200);  // about 5 readings per second
  }

  float avgDist = (sampleCount > 0) ? (sumDist / sampleCount) : 0.0;
  bool objectPresent = (avgDist > 0 && avgDist < PRESENCE_THRESHOLD_CM);

  Serial.print("Average distance over active window: ");
  Serial.print(avgDist);
  Serial.print(" cm, object present: ");
  Serial.println(objectPresent ? "true" : "false");

  // 4 - Send result to Firebase if app is ready
  if (app.ready()) {
    sendPresenceToFirebase(avgDist, objectPresent);

    // Allow some time for async result to complete
    unsigned long t1 = millis();
    while (!dbResult.isResult() && millis() - t1 < 2000) {
      app.loop();
      processData(dbResult);
      delay(10);
    }
  }

  // 5 - Enter deep sleep
  Serial.println("Entering deep sleep...");
  WiFi.disconnect(true);
  delay(100);

  esp_sleep_enable_timer_wakeup(SLEEP_TIME_S * 1000000ULL);
  esp_deep_sleep_start();
}

void loop() {
  // Not used. The device restarts from setup() after deep sleep.
}

// Measure distance using ultrasonic sensor
float measureDistance() {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long duration = pulseIn(echoPin, HIGH);
  float distance = duration * soundSpeed / 2.0;

  Serial.print("Distance: ");
  Serial.print(distance);
  Serial.println(" cm");
  return distance;
}

// Connect to WiFi
void connectToWiFi() {
  Serial.print("MAC address: ");
  Serial.println(WiFi.macAddress());

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Connecting to WiFi");
  int retry = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    retry++;
    if (retry > 20) {
      Serial.println("\nWiFi connect failed, restarting...");
      ESP.restart();
    }
  }
  Serial.println();
  Serial.println("WiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
}

// Initialize Firebase
void initFirebase() {
  Firebase.printf("Firebase Client v%s\n", FIREBASE_CLIENT_VERSION);

  ssl_client1.setInsecure();
  ssl_client2.setInsecure();

  ssl_client1.setHandshakeTimeout(5);
  ssl_client2.setHandshakeTimeout(5);

  Serial.println("Initializing Firebase app...");
  initializeApp(async_client1, app, getAuth(user_auth), processData, "authTask");

  app.getApp<RealtimeDatabase>(Database);
  Database.url(DB_URL);

  Serial.print("DB_URL in code: ");
  Serial.println(DB_URL);

  async_client1.setAsyncResult(dbResult);
}

// Send presence information to Firebase
void sendPresenceToFirebase(float avgDistance, bool objectPresent) {
  Serial.print("Sending presence data to Firebase... ");

  // Example path: /lab5/presence
  Database.set<float>(async_client1,
                      "/lab5/presence/distance_cm",
                      avgDistance,
                      dbResult);

  // Also store the boolean "object present" flag
  Database.set<bool>(async_client1,
                     "/lab5/presence/object_present",
                     objectPresent,
                     dbResult);

  if (async_client1.lastError().code() == 0) {
    Serial.println("ok");
  } else {
    Firebase.printf("Error sending data, msg: %s, code: %d\n",
                    async_client1.lastError().message().c_str(),
                    async_client1.lastError().code());
  }
}

// Handle Firebase async results and errors
void processData(AsyncResult &aResult) {
  if (!aResult.isResult())
    return;

  if (aResult.isError()) {
    Firebase.printf("Error task: %s, msg: %s, code: %d\n",
                    aResult.uid().c_str(),
                    aResult.error().message().c_str(),
                    aResult.error().code());
  }

  if (aResult.available()) {
    Firebase.printf("task: %s, payload: %s\n",
                    aResult.uid().c_str(),
                    aResult.c_str());
  }
}
