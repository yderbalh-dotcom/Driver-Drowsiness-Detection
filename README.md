Driver Drowsiness Detection System
A C++ and OpenCV project that demonstrates a camera-based driver
monitoring system. The project is intended to detect signs of driver
drowsiness by monitoring the driver's eyes and providing an alert when a
prolonged eye-closure condition is detected.
> \*\*Note:\*\* This is an educational prototype and should not be used as a
> certified or replacement automotive safety system.
Project Overview
Driver fatigue can reduce attention and reaction time while driving.
This project explores how computer vision can be used to monitor a
driver through a camera and provide a warning when possible drowsiness
is detected.
Features
Live camera input.
Image processing using OpenCV.
Face and eye detection.
Drowsiness-time monitoring.
Audio warning when the configured detection condition is reached.
Technologies Used
C++
OpenCV
Visual Studio
Repository Contents
`main.cpp` --- project source code.
`Project\_Report.pdf` --- project report.
`Driver Drowsiness Monitor.pdf` --- project presentation.
Requirements
A computer with a working webcam.
Visual Studio with a C++ development environment.
OpenCV installed and configured in the project.
How to Run
Clone or download this repository.
Open the C++ project in Visual Studio.
Make sure OpenCV is installed and its include/library paths are
configured.
Make sure the required OpenCV cascade XML files (if used by the
source code) are available at the paths expected by the program.
Build and run the project.
Allow camera access if Windows asks for permission.
Project Demonstration
When the program runs, it attempts to open the webcam and process the
camera frames. If the configured drowsiness condition is detected, the
program triggers an audio warning.
Disclaimer
This project is developed for educational and demonstration purposes
only. Camera-based detection can produce false positives and false
negatives. Do not rely on this prototype to prevent accidents or to make
real-world driving safety decisions.
Author
Project developed as an academic project.
---
For more information, see the project report and presentation included
in this repository.
