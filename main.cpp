#define NOMINMAX
#include <opencv2/opencv.hpp>
#include <iostream>
#include <windows.h>
#include <atomic>
#include <thread>
#include <string>
#include <cstdio>
#include <algorithm>
#include <vector>
#include <cmath>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
using namespace cv;
using namespace std;

// ============================================================
//                     DATA STRUCTURES
// ============================================================

struct AlarmEvent {
    int id = 0;
    double startSec = 0;      // seconds since session start
    double durationSec = 0;   // how long the eyes were closed
};

// ---------- 1) Circular Queue (last 60 frames) ----------
class CircularQueue {
    int* data;
    int cap, head, count;
public:
    CircularQueue(int c) : cap(c), head(0), count(0) { data = new int[c]; }
    ~CircularQueue() { delete[] data; }
    CircularQueue(const CircularQueue&) = delete;
    CircularQueue& operator=(const CircularQueue&) = delete;

    bool isFull() const { return count == cap; }
    int size() const { return count; }
    int capacity() const { return cap; }
    int dequeue() {
        int v = data[head];
        head = (head + 1) % cap;
        count--;
        return v;
    }
    void enqueue(int v) {
        if (isFull()) dequeue();
        data[(head + count) % cap] = v;
        count++;
    }
    int at(int i) const { return data[(head + i) % cap]; }
    int sum() const {
        int s = 0;
        for (int i = 0; i < count; i++) s += at(i);
        return s;
    }
};

// ---------- 2) Singly Linked List (alarm log) ----------
class EventList {
    struct Node { AlarmEvent ev; Node* next; };
    Node* head;
    Node* tail;
    int n;
public:
    EventList() : head(nullptr), tail(nullptr), n(0) {}
    ~EventList() { clear(); }
    EventList(const EventList&) = delete;
    EventList& operator=(const EventList&) = delete;

    int size() const { return n; }
    void append(const AlarmEvent& e) {
        Node* node = new Node{ e, nullptr };
        if (!head) head = tail = node;
        else { tail->next = node; tail = node; }
        n++;
    }
    AlarmEvent* last() { return tail ? &tail->ev : nullptr; }
    void removeLast() {
        if (!head) return;
        if (head == tail) { delete head; head = tail = nullptr; n = 0; return; }
        Node* p = head;
        while (p->next != tail) p = p->next;
        delete tail;
        tail = p;
        tail->next = nullptr;
        n--;
    }
    void clear() {
        while (head) { Node* t = head; head = head->next; delete t; }
        tail = nullptr; n = 0;
    }
    template <class F>
    void forEach(F f) const {
        for (Node* p = head; p; p = p->next) f(p->ev);
    }
    void print() const {
        printf("\n========== Alarm Log (%d) ==========\n", n);
        double longest = 0, total = 0;
        for (Node* p = head; p; p = p->next) {
            printf("#%d  start %02d:%02d  duration %.1fs\n", p->ev.id,
                   (int)p->ev.startSec / 60, (int)p->ev.startSec % 60, p->ev.durationSec);
            if (p->ev.durationSec > longest) longest = p->ev.durationSec;
            total += p->ev.durationSec;
        }
        printf("Longest: %.1fs | Total: %.1fs\n", longest, total);
        printf("====================================\n");
    }
};

// ---------- 3) Stack (linked, used for UNDO) ----------
class AlarmStack {
    struct SNode { AlarmEvent ev; SNode* next; };
    SNode* topNode;
    int n;
public:
    AlarmStack() : topNode(nullptr), n(0) {}
    ~AlarmStack() { clear(); }
    AlarmStack(const AlarmStack&) = delete;
    AlarmStack& operator=(const AlarmStack&) = delete;

    bool isEmpty() const { return topNode == nullptr; }
    int size() const { return n; }
    void push(const AlarmEvent& e) { topNode = new SNode{ e, topNode }; n++; }
    bool pop(AlarmEvent& out) {
        if (!topNode) return false;
        SNode* t = topNode;
        out = t->ev;
        topNode = t->next;
        delete t;
        n--;
        return true;
    }
    int topN(AlarmEvent* out, int k) const {      // copy up to k items from the top
        int c = 0;
        for (SNode* p = topNode; p && c < k; p = p->next) out[c++] = p->ev;
        return c;
    }
    void clear() { AlarmEvent tmp; while (pop(tmp)) {} }
};

// ---------- 4) Max-Heap / Priority Queue (longest alarms first) ----------
class MaxHeap {
    AlarmEvent a[128];
    int n = 0;
public:
    int size() const { return n; }
    void clear() { n = 0; }
    void insert(const AlarmEvent& e) {
        if (n == 128) return;
        int i = n++;
        a[i] = e;
        while (i > 0) {                              // sift up
            int p = (i - 1) / 2;
            if (a[p].durationSec >= a[i].durationSec) break;
            swap(a[p], a[i]);
            i = p;
        }
    }
    bool extractMax(AlarmEvent& out) {
        if (n == 0) return false;
        out = a[0];
        a[0] = a[--n];
        int i = 0;
        while (true) {                               // sift down
            int l = 2 * i + 1, r = l + 1, m = i;
            if (l < n && a[l].durationSec > a[m].durationSec) m = l;
            if (r < n && a[r].durationSec > a[m].durationSec) m = r;
            if (m == i) break;
            swap(a[m], a[i]);
            i = m;
        }
        return true;
    }
};

// ---------- 5) Binary Search Tree (alarms sorted by duration) ----------
class DurationBST {
    struct Node { AlarmEvent ev; Node* l; Node* r; };
    Node* root = nullptr;
    int n = 0;
    static void destroy(Node* p) { if (!p) return; destroy(p->l); destroy(p->r); delete p; }
    static int height(Node* p) { return p ? 1 + max(height(p->l), height(p->r)) : 0; }
    static void inorder(Node* p) {
        if (!p) return;
        inorder(p->l);
        printf("  #%d  %.1fs  (start %02d:%02d)\n", p->ev.id, p->ev.durationSec,
               (int)p->ev.startSec / 60, (int)p->ev.startSec % 60);
        inorder(p->r);
    }
public:
    DurationBST() {}
    ~DurationBST() { clear(); }
    DurationBST(const DurationBST&) = delete;
    DurationBST& operator=(const DurationBST&) = delete;

    int size() const { return n; }
    int getHeight() const { return height(root); }
    void clear() { destroy(root); root = nullptr; n = 0; }
    void insert(const AlarmEvent& e) {
        Node* nn = new Node{ e, nullptr, nullptr };
        n++;
        if (!root) { root = nn; return; }
        Node* p = root;
        while (true) {
            if (e.durationSec < p->ev.durationSec) {
                if (!p->l) { p->l = nn; return; }
                p = p->l;
            } else {
                if (!p->r) { p->r = nn; return; }
                p = p->r;
            }
        }
    }
    const AlarmEvent* minNode() const {
        Node* p = root; if (!p) return nullptr;
        while (p->l) p = p->l;
        return &p->ev;
    }
    const AlarmEvent* maxNode() const {
        Node* p = root; if (!p) return nullptr;
        while (p->r) p = p->r;
        return &p->ev;
    }
    void printSorted() const {
        printf("\n===== Alarms sorted by duration (BST in-order) =====\n");
        inorder(root);
        printf("====================================================\n");
    }
};

// ---------- 6) Hash Table with chaining (alarms per minute) ----------
class MinuteHash {
    struct Node { int key; int val; Node* next; };
    static const int B = 8;
    Node* b[B];
    int idx(int k) const { return ((k % B) + B) % B; }
public:
    MinuteHash() { for (int i = 0; i < B; i++) b[i] = nullptr; }
    ~MinuteHash() { clear(); }
    MinuteHash(const MinuteHash&) = delete;
    MinuteHash& operator=(const MinuteHash&) = delete;

    void clear() {
        for (int i = 0; i < B; i++) {
            Node* p = b[i];
            while (p) { Node* t = p; p = p->next; delete t; }
            b[i] = nullptr;
        }
    }
    void add(int k) {
        for (Node* p = b[idx(k)]; p; p = p->next)
            if (p->key == k) { p->val++; return; }
        b[idx(k)] = new Node{ k, 1, b[idx(k)] };
    }
    int get(int k) const {
        for (Node* p = b[idx(k)]; p; p = p->next)
            if (p->key == k) return p->val;
        return 0;
    }
};

// ============================================================
//                          SOUND
// ============================================================

// Loud police-style siren: a full-amplitude square wave whose pitch
// sweeps up and down (700 Hz <-> 1600 Hz), generated in memory as a WAV
// and played in a loop (no thread needed).
vector<unsigned char> sirenWav;
bool sirenPlaying = false;

void put32(vector<unsigned char>& v, unsigned x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF); }
void put16(vector<unsigned char>& v, unsigned x) { for (int i = 0; i < 2; i++) v.push_back((x >> (8 * i)) & 0xFF); }
void putTag(vector<unsigned char>& v, const char* s) { for (int i = 0; i < 4; i++) v.push_back((unsigned char)s[i]); }

void buildSiren() {
    const int sr = 44100;
    const int n = sr;                 // 1 second, looped
    const unsigned dataSize = n * 2;
    const double PI = 3.14159265358979;
    sirenWav.clear();
    putTag(sirenWav, "RIFF"); put32(sirenWav, 36 + dataSize);
    putTag(sirenWav, "WAVE"); putTag(sirenWav, "fmt ");
    put32(sirenWav, 16); put16(sirenWav, 1); put16(sirenWav, 1);
    put32(sirenWav, sr); put32(sirenWav, sr * 2); put16(sirenWav, 2); put16(sirenWav, 16);
    putTag(sirenWav, "data"); put32(sirenWav, dataSize);
    double phase = 0;
    for (int i = 0; i < n; i++) {
        double t = (double)i / n;
        double f = 700 + 900 * (t < 0.5 ? t * 2 : (1 - t) * 2);   // sweep up then down
        phase += 2 * PI * f / sr;
        short v = sin(phase) >= 0 ? 32000 : -32000;                // square wave = very loud
        put16(sirenWav, (unsigned short)v);
    }
}

void startSiren() {
    waveOutSetVolume(0, 0xFFFFFFFF);   // max volume for this app's wave device
    PlaySound((LPCTSTR)sirenWav.data(), NULL, SND_MEMORY | SND_ASYNC | SND_LOOP);
    sirenPlaying = true;
}

void stopSiren() {
    PlaySound(NULL, NULL, 0);
    sirenPlaying = false;
}

// ============================================================
//                      DRAWING HELPERS
// ============================================================

void txt(Mat& img, const string& s, Point o, double sc, Scalar c, int th = 1) {
    putText(img, s, o, FONT_HERSHEY_SIMPLEX, sc, c, th, LINE_AA);
}

void txtCenter(Mat& img, const string& s, Point c, double sc, Scalar col, int th = 1) {
    Size ts = getTextSize(s, FONT_HERSHEY_SIMPLEX, sc, th, nullptr);
    putText(img, s, Point(c.x - ts.width / 2, c.y + ts.height / 2),
            FONT_HERSHEY_SIMPLEX, sc, col, th, LINE_AA);
}

void fillRound(Mat& img, Rect r, int rad, Scalar c) {
    rectangle(img, Rect(r.x + rad, r.y, r.width - 2 * rad, r.height), c, FILLED);
    rectangle(img, Rect(r.x, r.y + rad, r.width, r.height - 2 * rad), c, FILLED);
    circle(img, Point(r.x + rad, r.y + rad), rad, c, FILLED, LINE_AA);
    circle(img, Point(r.x + r.width - rad - 1, r.y + rad), rad, c, FILLED, LINE_AA);
    circle(img, Point(r.x + rad, r.y + r.height - rad - 1), rad, c, FILLED, LINE_AA);
    circle(img, Point(r.x + r.width - rad - 1, r.y + r.height - rad - 1), rad, c, FILLED, LINE_AA);
}

void overlayRect(Mat& img, Rect r, Scalar color, double alpha) {
    r &= Rect(0, 0, img.cols, img.rows);
    if (r.empty()) return;
    Mat roi = img(r);
    Mat box(roi.size(), roi.type(), color);
    addWeighted(box, alpha, roi, 1.0 - alpha, 0, roi);
}

void drawCorners(Mat& img, Rect r, Scalar color, int t = 3) {
    int L = min(r.width, r.height) / 5;
    Point tl(r.x, r.y), tr(r.x + r.width, r.y);
    Point bl(r.x, r.y + r.height), br(r.x + r.width, r.y + r.height);
    line(img, tl, Point(tl.x + L, tl.y), color, t, LINE_AA);
    line(img, tl, Point(tl.x, tl.y + L), color, t, LINE_AA);
    line(img, tr, Point(tr.x - L, tr.y), color, t, LINE_AA);
    line(img, tr, Point(tr.x, tr.y + L), color, t, LINE_AA);
    line(img, bl, Point(bl.x + L, bl.y), color, t, LINE_AA);
    line(img, bl, Point(bl.x, bl.y - L), color, t, LINE_AA);
    line(img, br, Point(br.x - L, br.y), color, t, LINE_AA);
    line(img, br, Point(br.x, br.y - L), color, t, LINE_AA);
}

// A dark rounded card with a small title
void card(Mat& img, Rect r, const string& title, Scalar accent) {
    fillRound(img, r, 10, Scalar(46, 42, 40));
    rectangle(img, Rect(r.x + 12, r.y + 12, 4, 12), accent, FILLED);
    txt(img, title, Point(r.x + 22, r.y + 23), 0.45, Scalar(225, 225, 225), 1);
}

// ============================================================
//                            MAIN
// ============================================================

int main() {
    CascadeClassifier faceCascade, eyeCascade;
    // looks in ./cascades first (works from the project folder), then in C:/cascades
    auto loadCascade = [](CascadeClassifier& c, const string& name) {
        return c.load("cascades/" + name) || c.load("C:/cascades/" + name);
    };
    if (!loadCascade(faceCascade, "haarcascade_frontalface_default.xml")) {
        cout << "Cannot load face file (put it in .\\cascades or C:\\cascades)" << endl; return -1;
    }
    if (!loadCascade(eyeCascade, "haarcascade_eye.xml")) {
        cout << "Cannot load eye file (put it in .\\cascades or C:\\cascades)" << endl; return -1;
    }

    VideoCapture cap(0, CAP_DSHOW);
    if (!cap.isOpened()) {
        cout << "Cannot open camera" << endl; return -1;
    }
    cap.set(CAP_PROP_FRAME_WIDTH, 640);
    cap.set(CAP_PROP_FRAME_HEIGHT, 480);

    buildSiren();

    // ----- our data structures -----
    CircularQueue history(60);   // 1) last 60 frames
    EventList log;               // 2) full alarm log
    AlarmStack recent;           // 3) undo stack
    MaxHeap heap;                // 4) longest alarms
    DurationBST bst;             // 5) alarms sorted by duration
    MinuteHash perMinute;        // 6) alarms per minute

    AlarmEvent top3[3];
    int topCount = 0;

    // rebuild heap / bst / hash from the linked list
    auto rebuildStats = [&]() {
        heap.clear(); bst.clear(); perMinute.clear();
        log.forEach([&](const AlarmEvent& e) {
            heap.insert(e);
            bst.insert(e);
            perMinute.add((int)e.startSec / 60);
        });
        MaxHeap tmp = heap;
        topCount = 0;
        AlarmEvent e;
        while (topCount < 3 && tmp.extractMax(e)) top3[topCount++] = e;
    };

    const int PW = 320;                 // side panel width
    const int ALARM_AFTER = 15;
    int closedFrames = 0;
    int alarmCount = 0;
    int nextId = 0;
    bool wasAlarm = false;
    int64 startTick = getTickCount();
    int64 closeStart = 0;
    double closedSeconds = 0;
    int flashCounter = 0;

    // Colors (BGR)
    Scalar green(96, 200, 76), orange(0, 165, 255), red(60, 60, 235);
    Scalar grayC(150, 150, 150), accent(255, 200, 80), white(255, 255, 255);

    Mat raw, gray, canvas;
    char buf[200];

    // ----- detection helpers -----
    Ptr<CLAHE> clahe = createCLAHE(2.0, Size(8, 8));   // local contrast (better than equalizeHist)
    CircularQueue eyeVotes(8);   // Queue reused: last 8 frames, 1 = eyes seen, 0 = not seen
    Rect lastFace;               // remember the face for a few frames
    int faceLostFrames = 0;

    while (true) {
        cap >> raw;
        if (raw.empty()) break;
        flip(raw, raw, 1);

        if (canvas.empty())
            canvas = Mat(max(raw.rows, 480), raw.cols + PW, CV_8UC3);
        canvas.setTo(Scalar(30, 27, 26));
        Mat frame = canvas(Rect(0, 0, raw.cols, raw.rows));
        raw.copyTo(frame);

        // ---------- detection ----------
        cvtColor(raw, gray, COLOR_BGR2GRAY);
        clahe->apply(gray, gray);

        // 1) face: biggest face, and keep the last one for up to 5 frames if it flickers
        vector<Rect> faces;
        int minF = raw.cols / 6;
        faceCascade.detectMultiScale(gray, faces, 1.1, 5, 0, Size(minF, minF));

        bool faceFound = false;
        bool eyesOpenNow = false;
        vector<Rect> eyeRects;
        Rect face;

        if (!faces.empty()) {
            face = faces[0];
            for (auto& f : faces)
                if (f.area() > face.area()) face = f;
            lastFace = face;
            faceLostFrames = 0;
            faceFound = true;
        } else if (lastFace.area() > 0 && faceLostFrames < 5) {
            face = lastFace;
            faceLostFrames++;
            faceFound = true;
        }

        // 2) eyes: search each eye separately inside the eye band of the face
        //    (20%..60% of the face height), so forehead / nose / mouth are ignored
        if (faceFound) {
            Rect imgRect(0, 0, gray.cols, gray.rows);
            face &= imgRect;
            Rect band(face.x, face.y + face.height * 20 / 100, face.width, face.height * 40 / 100);
            band &= imgRect;
            Rect halves[2] = {
                Rect(band.x, band.y, band.width / 2, band.height),
                Rect(band.x + band.width / 2, band.y, band.width - band.width / 2, band.height)
            };
            int minE = max(12, face.width / 9);
            int maxE = face.width / 3;
            for (int s = 0; s < 2; s++) {
                vector<Rect> eyes;
                eyeCascade.detectMultiScale(gray(halves[s]), eyes, 1.05, 3, 0,
                                            Size(minE, minE), Size(maxE, maxE));
                if (!eyes.empty()) {
                    Rect best = eyes[0];
                    for (auto& e : eyes)
                        if (e.area() > best.area()) best = e;
                    eyeRects.push_back(Rect(halves[s].x + best.x, halves[s].y + best.y,
                                            best.width, best.height));
                    eyesOpenNow = true;          // at least one eye seen
                }
            }
        }

        // 3) smoothing: Haar misses open eyes in some frames, so the eyes count as
        //    "closed" only if they were seen in fewer than 2 of the last 8 frames
        if (faceFound) eyeVotes.enqueue(eyesOpenNow ? 1 : 0);
        bool eyesOpenSmooth = eyeVotes.size() < 8 || eyeVotes.sum() >= 2;

        bool eyeClosedNow = faceFound && !eyesOpenSmooth;
        if (eyeClosedNow) {
            if (closedFrames == 0) closeStart = getTickCount();
            closedFrames++;
        } else {
            closedFrames = 0;
        }

        // Queue: push state, compute PERCLOS
        if (faceFound) history.enqueue(eyeClosedNow ? 1 : 0);
        int perclos = history.size() > 0 ? history.sum() * 100 / history.size() : 0;

        bool isAlarm = closedFrames >= ALARM_AFTER;
        bool isWarning = !isAlarm && (closedFrames > 0 || (history.isFull() && perclos >= 40));
        closedSeconds = closedFrames > 0 ? (getTickCount() - closeStart) / getTickFrequency() : 0;
        double elapsed = (getTickCount() - startTick) / getTickFrequency();

        // new alarm -> list + stack
        if (isAlarm && !wasAlarm) {
            alarmCount++;
            AlarmEvent ev;
            ev.id = ++nextId; ev.startSec = elapsed; ev.durationSec = closedSeconds;
            log.append(ev);
            recent.push(ev);
        }
        if (isAlarm && log.last()) log.last()->durationSec = closedSeconds;
        // alarm just ended -> update heap / bst / hash
        if (!isAlarm && wasAlarm) rebuildStats();
        wasAlarm = isAlarm;
        if (isAlarm && !sirenPlaying) startSiren();
        if (!isAlarm && sirenPlaying) stopSiren();

        Scalar stateColor = !faceFound ? grayC : isAlarm ? red : isWarning ? orange : green;
        string stateText = !faceFound ? "NO FACE" : isAlarm ? "ALARM" : isWarning ? "WARNING" : "AWAKE";

        // ---------- VIDEO AREA ----------
        if (faceFound) {
            drawCorners(frame, face, stateColor, 3);
            for (auto& e : eyeRects)
                ellipse(frame, Point(e.x + e.width / 2, e.y + e.height / 2),
                        Size(e.width / 2, e.height / 2), 0, 0, 360, accent, 2, LINE_AA);
        }

        if (isAlarm) {
            flashCounter++;
            if ((flashCounter / 4) % 2 == 0)
                overlayRect(frame, Rect(0, 0, frame.cols, frame.rows), Scalar(0, 0, 255), 0.35);
            txtCenter(frame, "WAKE UP!", Point(frame.cols / 2, frame.rows / 2), 2.2, white, 5);
        } else {
            flashCounter = 0;
        }

        // top bar
        overlayRect(frame, Rect(0, 0, frame.cols, 54), Scalar(25, 22, 20), 0.75);
        txt(frame, "DRIVER DROWSINESS MONITOR", Point(16, 34), 0.7, white, 2);
        Rect pill(frame.cols - 150, 12, 135, 30);
        fillRound(frame, pill, 15, stateColor);
        txtCenter(frame, stateText, Point(pill.x + pill.width / 2, pill.y + pill.height / 2),
                  0.55, Scalar(20, 20, 20), 2);

        // bottom bar
        int barH = 74, barY = frame.rows - barH;
        overlayRect(frame, Rect(0, barY, frame.cols, barH), Scalar(25, 22, 20), 0.75);
        int bx = 16, by = barY + 12, bw = 220, bh = 14;
        fillRound(frame, Rect(bx, by, bw, bh), 7, Scalar(80, 80, 80));
        int fill = (int)(bw * min(1.0, (double)closedFrames / ALARM_AFTER));
        if (fill > 14) fillRound(frame, Rect(bx, by, fill, bh), 7, stateColor);
        else if (fill > 0) rectangle(frame, Rect(bx, by, fill, bh), stateColor, FILLED);
        txt(frame, "eyes closed", Point(bx, by + 34), 0.45, Scalar(210, 210, 210));

        sprintf_s(buf, "Closed: %.1fs", closedSeconds);
        txt(frame, buf, Point(260, by + 12), 0.55, white);
        sprintf_s(buf, "Alarms: %d", alarmCount);
        txt(frame, buf, Point(260, by + 34), 0.55, white);
        sprintf_s(buf, "Session %02d:%02d", (int)elapsed / 60, (int)elapsed % 60);
        txt(frame, buf, Point(frame.cols - 160, by + 12), 0.55, white);
        txt(frame, "L:log  S:sorted  U:undo  R:reset  ESC:exit",
            Point(16, barY + barH - 8), 0.42, Scalar(180, 180, 180));

        // ---------- SIDE PANEL ----------
        int px = raw.cols;
        int cx0 = px + 12, cw = PW - 24;

        // (a) PERCLOS gauge  [uses the Circular Queue]
        Rect c1(cx0, 8, cw, 118);
        card(canvas, c1, "PERCLOS  (Circular Queue)", accent);
        Point gc(px + PW / 2, 108);
        Scalar gcol = perclos < 20 ? green : perclos < 40 ? orange : red;
        ellipse(canvas, gc, Size(68, 68), 0, 180, 360, Scalar(75, 70, 68), 10, LINE_AA);
        if (perclos > 0)
            ellipse(canvas, gc, Size(68, 68), 0, 180, 180 + perclos * 1.8, gcol, 10, LINE_AA);
        sprintf_s(buf, "%d%%", perclos);
        txtCenter(canvas, buf, Point(gc.x, gc.y - 18), 0.95, white, 2);
        txtCenter(canvas, "closed in last 60 frames", Point(gc.x, gc.y + 2), 0.38, Scalar(190, 190, 190));

        // (b) frame timeline  [Circular Queue]
        Rect c2(cx0, 132, cw, 56);
        card(canvas, c2, "LAST 60 FRAMES", accent);
        int tx = cx0 + (cw - 240) / 2, ty = c2.y + 32, tw = 4, th = 16;
        for (int i = 0; i < history.capacity(); i++) {
            Rect cell(tx + i * tw, ty, tw - 1, th);
            if (i < history.size())
                rectangle(canvas, cell, history.at(i) ? red : green, FILLED);
            else
                rectangle(canvas, cell, Scalar(70, 66, 64), FILLED);
        }

        // (c) top 3 longest alarms  [Max-Heap]
        Rect c3(cx0, 194, cw, 84);
        card(canvas, c3, "TOP 3 LONGEST  (Max-Heap)", orange);
        double maxDur = topCount > 0 ? max(top3[0].durationSec, 0.1) : 1.0;
        for (int i = 0; i < 3; i++) {
            int ry = c3.y + 44 + i * 18;
            if (i < topCount) {
                sprintf_s(buf, "%d. #%d @%02d:%02d", i + 1, top3[i].id,
                          (int)top3[i].startSec / 60, (int)top3[i].startSec % 60);
                txt(canvas, buf, Point(c3.x + 12, ry), 0.45, white);
                int w = (int)(70 * top3[i].durationSec / maxDur);
                fillRound(canvas, Rect(c3.x + 140, ry - 9, max(w, 6), 9), 4, orange);
                sprintf_s(buf, "%.1fs", top3[i].durationSec);
                txt(canvas, buf, Point(c3.x + 140 + max(w, 6) + 6, ry), 0.42, Scalar(220, 220, 220));
            } else {
                txt(canvas, "-", Point(c3.x + 12, ry), 0.45, Scalar(110, 110, 110));
            }
        }

        // (d) alarms per minute  [Hash Table]
        Rect c4(cx0, 284, cw, 84);
        card(canvas, c4, "ALARMS / MINUTE  (Hash Table)", green);
        int curMin = (int)elapsed / 60;
        int counts[6], maxc = 1;
        for (int i = 0; i < 6; i++) {
            int m = curMin - 5 + i;
            counts[i] = m >= 0 ? perMinute.get(m) : 0;
            maxc = max(maxc, counts[i]);
        }
        int baseY = c4.y + 66;
        for (int i = 0; i < 6; i++) {
            int m = curMin - 5 + i;
            int x = c4.x + 18 + i * 44;
            int h = counts[i] * 26 / maxc;
            Scalar bc = (i == 5) ? accent : Scalar(150, 150, 150);
            rectangle(canvas, Rect(x, baseY - 26, 28, 26), Scalar(60, 56, 54), FILLED);
            if (h > 0) rectangle(canvas, Rect(x, baseY - h, 28, h), bc, FILLED);
            if (counts[i] > 0) {
                sprintf_s(buf, "%d", counts[i]);
                txtCenter(canvas, buf, Point(x + 14, baseY - 33), 0.4, white);
            }
            if (m >= 0) {
                sprintf_s(buf, "m%d", m);
                txtCenter(canvas, buf, Point(x + 14, baseY + 10), 0.36, Scalar(180, 180, 180));
            }
        }

        // (e) stack + BST + list info
        Rect c5(cx0, 374, cw, 98);
        card(canvas, c5, "STACK / BST / LIST", Scalar(200, 120, 255));
        txt(canvas, "Stack (undo)", Point(c5.x + 12, c5.y + 42), 0.42, Scalar(200, 150, 255));
        AlarmEvent st[3];
        int sc = recent.topN(st, 3);
        for (int i = 0; i < 3; i++) {
            int ry = c5.y + 58 + i * 15;
            if (i < sc) {
                sprintf_s(buf, "%s #%d  %.1fs", i == 0 ? ">" : " ", st[i].id, st[i].durationSec);
                txt(canvas, buf, Point(c5.x + 12, ry), 0.42, white);
            } else {
                txt(canvas, i == 0 ? "empty" : "", Point(c5.x + 12, ry), 0.42, Scalar(110, 110, 110));
            }
        }
        txt(canvas, "BST / List", Point(c5.x + 150, c5.y + 42), 0.42, Scalar(200, 150, 255));
        sprintf_s(buf, "nodes %d  height %d", bst.size(), bst.getHeight());
        txt(canvas, buf, Point(c5.x + 150, c5.y + 58), 0.4, white);
        const AlarmEvent* mn = bst.minNode();
        const AlarmEvent* mx = bst.maxNode();
        if (mn && mx) sprintf_s(buf, "min %.1fs max %.1fs", mn->durationSec, mx->durationSec);
        else sprintf_s(buf, "min - max -");
        txt(canvas, buf, Point(c5.x + 150, c5.y + 73), 0.4, white);
        sprintf_s(buf, "log: %d alarms", log.size());
        txt(canvas, buf, Point(c5.x + 150, c5.y + 88), 0.4, white);

        imshow("Driver Drowsiness Monitor", canvas);
        int key = waitKey(1);
        if (key == 27) break;                                       // ESC
        if (key == 'l' || key == 'L') log.print();                  // linked list
        if (key == 's' || key == 'S') bst.printSorted();            // BST in-order
        if ((key == 'u' || key == 'U') && !isAlarm) {               // undo (stack)
            AlarmEvent removed;
            if (recent.pop(removed)) {
                log.removeLast();
                alarmCount--;
                rebuildStats();
                printf("Undo alarm #%d\n", removed.id);
            }
        }
        if (key == 'r' || key == 'R') {                             // reset
            alarmCount = 0;
            log.clear();
            recent.clear();
            rebuildStats();
        }
    }

    stopSiren();
    return 0;
}
