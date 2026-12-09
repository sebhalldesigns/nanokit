# Assemble the static site: app/ + glue + WASM core. Run with cmake -P (see web.cmake).
# The entry page becomes index.html with two changes: nanokit-web.js is loaded first, and every
# <script> is marked type="text/nk-defer" so it runs only once the core is ready (glue re-injects it).
file(REMOVE_RECURSE ${OUT_DIR})
file(COPY ${APP_DIR}/ DESTINATION ${OUT_DIR})
file(COPY ${WEB_DIR}/nanokit-web.js ${BIN_DIR}/nanokit_app.js ${BIN_DIR}/nanokit_app.wasm DESTINATION ${OUT_DIR})
file(READ ${APP_DIR}/${ENTRY} html)
string(REPLACE "<script" "<script type=\"text/nk-defer\"" html "${html}")
if(html MATCHES "<head>")
    string(REPLACE "<head>" "<head>\n<script src=\"nanokit-web.js\"></script>" html "${html}")
else()
    set(html "<script src=\"nanokit-web.js\"></script>\n${html}")
endif()
file(WRITE ${OUT_DIR}/index.html "${html}")
