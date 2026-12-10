package org.develz.crawl;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.text.Editable;
import android.text.TextWatcher;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.Spinner;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileWriter;
import java.io.IOException;

import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatActivity;
import androidx.appcompat.widget.SwitchCompat;

public class DCSSLauncher extends AppCompatActivity implements AdapterView.OnItemSelectedListener, TextWatcher, CompoundButton.OnCheckedChangeListener {

    public final static String TAG = "LAUNCHER";

    private static final String INIT_FILE = "/init.txt";

    private static final int DEFAULT_KEYBOARD = 0;
    private static final boolean DEFAULT_FULL_SCREEN = true;

    // Crawl's init file
    private File initFile;

    // Android options
    private SharedPreferences preferences;

    // Current keyboard type
    private int keyboardOption;

    // Extra keyboard options
    private int extraKeyboardOption;

    private SwitchCompat touchWheel;
    private SwitchCompat touchBar;

    // Keyboard size input
    EditText ksizeEditText;

    // Keyboard size in pixels
    private float keyboardSizePx;

    // Default keyboard size in dp
    private int defaultKbSizeDp;

    // Screen density
    private float density;

    // Full screen input
    SwitchCompat fullScreenSwitch;

    // Full screen
    private boolean fullScreen;

    @Override
    protected void onCreate(Bundle savedInstanceState) {

        super.onCreate(savedInstanceState);
        setContentView(R.layout.launcher);

        findViewById(R.id.startButton).setOnClickListener(this::startGame);
        findViewById(R.id.editInitFile).setOnClickListener(this::editInitFile);
        findViewById(R.id.morgueButton).setOnClickListener(this::openMorgue);
        findViewById(R.id.modsButton).setOnClickListener(this::openMods);

        boolean isPC = getPackageManager().hasSystemFeature(PackageManager.FEATURE_PC);
        boolean isTV = getPackageManager().hasSystemFeature(PackageManager.FEATURE_LEANBACK);
        int defaultKeyboard = 1;
        if (isPC || isTV) {
            defaultKeyboard = 0;
        }

        preferences = getPreferences(Context.MODE_PRIVATE);
        keyboardOption = preferences.getInt("keyboard", defaultKeyboard);
        extraKeyboardOption = preferences.getInt("extra_keyboard", DEFAULT_KEYBOARD);
        fullScreen = preferences.getBoolean("full_screen", DEFAULT_FULL_SCREEN);

        // Density is the relationship between px and dp
        density = getResources().getDisplayMetrics().density;
        defaultKbSizeDp = Math.round(getResources().getDimension(R.dimen.key_height) / density);
        int keyboardSizeDp = preferences.getInt("keyboard_size", defaultKbSizeDp);
        keyboardSizePx = keyboardSizeDp * density;

        // Keyboard spinner
        Spinner keyboardSpinner = findViewById(R.id.keyboardSpinner);
        ArrayAdapter<CharSequence> arrayAdapter = ArrayAdapter.createFromResource(
                this, R.array.keyboard_options, android.R.layout.simple_spinner_item);
        arrayAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        keyboardSpinner.setAdapter(arrayAdapter);
        keyboardSpinner.setOnItemSelectedListener(this);
        keyboardSpinner.setSelection(keyboardOption);

        // Extra keyboard spinner
        Spinner extraKeyboardSpinner = findViewById(R.id.extraKeyboardSpinner);
        ArrayAdapter<CharSequence> extraArrayAdapter = ArrayAdapter.createFromResource(
                this, R.array.extra_keyboard_options, android.R.layout.simple_spinner_item);
        extraArrayAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        extraKeyboardSpinner.setAdapter(extraArrayAdapter);
        extraKeyboardSpinner.setOnItemSelectedListener(this);
        extraKeyboardSpinner.setSelection(extraKeyboardOption);

        // Keyboard size input
        ksizeEditText = findViewById(R.id.keyboardSize);
        ksizeEditText.setText(Integer.toString(keyboardSizeDp));
        ksizeEditText.addTextChangedListener(this);

        // Full screen switch
        fullScreenSwitch = findViewById(R.id.fullScreen);
        fullScreenSwitch.setChecked(fullScreen);
        fullScreenSwitch.setOnCheckedChangeListener(this);

        touchWheel = findViewById(R.id.touchWheel);
        touchBar = findViewById(R.id.touchBar);
        touchWheel.setChecked(preferences.getBoolean(DcssTouch.WHEEL, true));
        touchBar.setChecked(preferences.getBoolean(DcssTouch.BAR, true));
        touchWheel.setOnCheckedChangeListener(this);
        touchBar.setOnCheckedChangeListener(this);
        findViewById(R.id.wheelSlots).setOnClickListener(v -> editWheelSlots());
        updateTouchOptions();
        setupIconSize(R.id.wheelIconSize, DcssTouch.WHEEL_SIZE, R.string.touch_wheel_size);
        setupIconSize(R.id.barIconSize, DcssTouch.BAR_SIZE, R.string.touch_bar_size);

        // Create the init file if needed
        initFile = new File(getExternalFilesDir(null)+INIT_FILE);
        resetInitFile(false);

        // TV users get a warning
        if (isTV) {
            boolean shown = preferences.getBoolean("tv_warning_shown", false);
            if (!shown) {
                AlertDialog.Builder builder = new AlertDialog.Builder(DCSSLauncher.this);
                builder.setMessage(R.string.tv_warning);
                builder.setCancelable(false);
                builder.setNegativeButton(R.string.ok, (dialog, which) -> {
                    dialog.cancel();
                });
                builder.create().show();
                preferences.edit().putBoolean("tv_warning_shown", true).apply();
            }
        }
    }

    // Start game
    private void startGame(View v) {
        Intent intent = new Intent(getBaseContext(), DungeonCrawlStoneSoup.class);
        intent.putExtra("keyboard", keyboardOption);
        intent.putExtra("extra_keyboard", touchBar.isChecked() ? 0 : extraKeyboardOption);
        intent.putExtra(DcssTouch.WHEEL, touchWheel.isChecked());
        intent.putExtra(DcssTouch.BAR, touchBar.isChecked());
        intent.putExtra(DcssTouch.SLOTS, wheelSlots());
        intent.putExtra(DcssTouch.WHEEL_SIZE, iconSize(DcssTouch.WHEEL_SIZE));
        intent.putExtra(DcssTouch.BAR_SIZE, iconSize(DcssTouch.BAR_SIZE));
        intent.putExtra("keyboard_size", Math.round(keyboardSizePx));
        intent.putExtra("full_screen", fullScreen);
        startActivity(intent);
    }

    // Reset the init file
    private void resetInitFile(boolean force) {
        if (!initFile.exists() || force) {
            try {
                FileWriter writer = new FileWriter(initFile);
                writer.close();
            } catch (IOException e) {
                Log.e(TAG, "Can't write init file: " + e.getMessage());
            }
        }
    }

    // Edit init file
    private void editInitFile(View v) {
        Intent intent = new Intent(getBaseContext(), DCSSTextEditor.class);
        intent.putExtra("file", initFile);
        startActivity(intent);
    }

    // Open morgue
    private void openMorgue(View v) {
        Intent intent = new Intent(getBaseContext(), DCSSMorgue.class);
        startActivity(intent);
    }

    // Open mods
    private void openMods(View v) {
        Intent intent = new Intent(getBaseContext(), DCSSMods.class);
        startActivity(intent);
    }

    // Keyboard changed
    @Override
    public void onItemSelected(AdapterView<?> parent, View view, int position, long id) {
        if (parent.getId() == R.id.keyboardSpinner) {
            keyboardOption = position;
            preferences.edit().putInt("keyboard", position).apply();
        } else if (parent.getId() == R.id.extraKeyboardSpinner) {
            extraKeyboardOption = position;
            preferences.edit().putInt("extra_keyboard", position).apply();
        }
    }

    @Override
    public void onNothingSelected(AdapterView<?> parent) {
        // This shouldn't happen
    }

    @Override
    public void beforeTextChanged(CharSequence charSequence, int i, int i1, int i2) {}

    @Override
    public void onTextChanged(CharSequence charSequence, int i, int i1, int i2) {
        try {
            int keyboardSizeDp = Integer.parseInt(charSequence.toString());
            keyboardSizePx = keyboardSizeDp * density;
            preferences.edit().putInt("keyboard_size", keyboardSizeDp).apply();
        } catch (NumberFormatException e) {
            Log.e(TAG, "Invalid keyboard size: " + e.getMessage());
            keyboardSizePx = defaultKbSizeDp * density;
            ksizeEditText.setText(Integer.toString(defaultKbSizeDp));
        }
    }

    @Override
    public void afterTextChanged(Editable editable) {}

    @Override
    public void onCheckedChanged(CompoundButton compoundButton, boolean b) {
        int id = compoundButton.getId();
        if (id == R.id.fullScreen) {
            fullScreen = b;
            preferences.edit().putBoolean("full_screen", fullScreen).apply();
        } else if (id == R.id.touchWheel || id == R.id.touchBar) {
            preferences.edit().putBoolean(id == R.id.touchWheel ? DcssTouch.WHEEL : DcssTouch.BAR, b).apply();
            updateTouchOptions();
        }
    }

    private void updateTouchOptions() {
        findViewById(R.id.wheelSlots).setEnabled(touchWheel.isChecked());
        findViewById(R.id.extraKeyboardSpinnerLayout).setVisibility(
            touchBar.isChecked() ? View.GONE : View.VISIBLE);
    }

    private static final int[] ICON_SIZES = {75, 100, 125, 150, 175, 200};

    private int iconSize(String key) {
        int fallback = key.equals(DcssTouch.WHEEL_SIZE)
            ? DcssTouch.DEFAULT_WHEEL_SIZE : DcssTouch.DEFAULT_ICON_SIZE;
        int size = preferences.getInt(key, fallback);
        for (int valid : ICON_SIZES) {
            if (size == valid)
                return size;
        }
        return fallback;
    }

    private void setupIconSize(int id, String key, int title) {
        TextView button = findViewById(id);
        button.setText(getString(R.string.touch_icon_size_value, getString(title), iconSize(key)));
        button.setOnClickListener(v -> {
            String[] sizes = new String[ICON_SIZES.length];
            int checked = 0;
            for (int i = 0; i < sizes.length; ++i) {
                sizes[i] = getString(R.string.touch_icon_size_percent, ICON_SIZES[i]);
                if (ICON_SIZES[i] == iconSize(key))
                    checked = i;
            }
            new AlertDialog.Builder(this).setTitle(title)
                .setSingleChoiceItems(sizes, checked, (dialog, which) -> {
                    int size = ICON_SIZES[which];
                    preferences.edit().putInt(key, size).apply();
                    button.setText(getString(R.string.touch_icon_size_value, getString(title), size));
                    dialog.dismiss();
                })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
        });
    }

    private String wheelSlots() {
        String slots = preferences.getString(DcssTouch.SLOTS, DcssTouch.DEFAULT_SLOTS);
        // Migrate the original preset. Other saved directions retain their slot IDs.
        return slots.matches("[0-9A-D]{8}") && !slots.equals("01234567")
            ? slots : DcssTouch.DEFAULT_SLOTS;
    }

    private void editWheelSlots() {
        String slots = wheelSlots();
        String[] directions = getResources().getStringArray(R.array.wheel_directions);
        Spinner[] fields = new Spinner[directions.length];
        LinearLayout rows = new LinearLayout(this);
        rows.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(20 * density);
        int gap = Math.round(8 * density);
        rows.setPadding(padding, gap, padding, gap);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(rows);

        ArrayAdapter<CharSequence> actions = new ArrayAdapter<CharSequence>(
            this, android.R.layout.simple_spinner_item,
            getResources().getTextArray(R.array.wheel_actions)) {
            @Override
            public View getView(int position, View recycled, ViewGroup parent) {
                TextView option = (TextView) super.getView(position, recycled, parent);
                option.setTextSize(16);
                option.setTextColor(Color.WHITE);
                option.setTypeface(Typeface.DEFAULT);
                return option;
            }

            @Override
            public View getDropDownView(int position, View recycled, ViewGroup parent) {
                TextView option = (TextView) super.getDropDownView(position, recycled, parent);
                option.setTextSize(16);
                option.setTypeface(Typeface.DEFAULT);
                return option;
            }
        };
        actions.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        for (int i = 0; i < directions.length; ++i) {
            TextView label = new TextView(this);
            label.setText(directions[i]);
            label.setTextSize(14);
            label.setTextColor(0xffb9ded6);
            label.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
            label.setPadding(0, gap, 0, gap / 2);
            rows.addView(label);
            Spinner field = new Spinner(this);
            field.setId(View.generateViewId());
            label.setLabelFor(field.getId());
            field.setContentDescription(directions[i]);
            field.setAdapter(actions);
            field.setSelection(Character.digit(slots.charAt(i), 16));
            LinearLayout box = new LinearLayout(this);
            GradientDrawable outline = new GradientDrawable();
            outline.setColor(0xff252a2a);
            outline.setCornerRadius(gap);
            outline.setStroke(Math.max(1, Math.round(density)), 0xff727e7a);
            box.setBackground(outline);
            box.setPadding(gap, 0, gap, 0);
            field.setMinimumHeight(Math.round(48 * density));
            box.addView(field, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            rows.addView(box);
            fields[i] = field;
        }

        TextView title = new TextView(this);
        title.setText(R.string.touch_wheel_slots);
        title.setTextSize(22);
        title.setTextColor(Color.WHITE);
        title.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        title.setPadding(padding, padding, padding, gap);
        AlertDialog dialog = new AlertDialog.Builder(this)
            .setCustomTitle(title)
            .setView(scroll)
            .setNegativeButton(R.string.touch_wheel_cancel, null)
            .setNeutralButton(R.string.touch_wheel_reset, null)
            .setPositiveButton(R.string.touch_wheel_save, (d, which) -> {
                StringBuilder value = new StringBuilder(fields.length);
                for (Spinner field : fields)
                    value.append(Character.toUpperCase(Character.forDigit(
                        field.getSelectedItemPosition(), 16)));
                preferences.edit().putString(DcssTouch.SLOTS, value.toString()).apply();
            })
            .create();
        dialog.show();
        for (int button : new int[] { AlertDialog.BUTTON_NEUTRAL,
                                       AlertDialog.BUTTON_NEGATIVE, AlertDialog.BUTTON_POSITIVE })
            dialog.getButton(button).setTextSize(14);
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
            for (int i = 0; i < fields.length; ++i)
                fields[i].setSelection(Character.digit(DcssTouch.DEFAULT_SLOTS.charAt(i), 16));
        });
    }

}
