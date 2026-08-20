console.log("JavaScript file successfully loaded!");

const button = document.getElementById("testButton");
const message = document.getElementById("message");

if (button && message) {
    button.addEventListener("click", function () {
        message.textContent = "JavaScript is working!";
        message.style.color = "#8ab4f8";
    });
}
